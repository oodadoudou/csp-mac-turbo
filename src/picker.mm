#include "picker.h"

#include <algorithm>
#include <cmath>

#include "board.h"
#include "csp_build.h"
#include "csp_colour.h"
#include "grey.h"
#include "language.h"
#include "log.h"
#include "picker_layout.h"
#include "picker_more.h"
#include "picker_views.h"
#include "pigment.h"
#include "settings.h"
#include "swatch_strip.h"

using namespace turbo;

namespace {

constexpr CGFloat kLabel = 44, kEnglishLabel = 64, kNumber = 30, kButton = 26;
constexpr int kRows = layout::kRows;
constexpr NSTimeInterval kPoll = 1.0 / 15;
constexpr double kNeutral = 0.002;  // below this chroma a colour has no hue of its own
NSString *const kOrigin = @"pickerOrigin", *const kUnpinned = @"pickerUnpinned", *const kLarge = @"pickerLarge", *const kPaint = @"pickerPaint", *const kWheel = @"pickerWheel";
NSString *const kSizes[] = {@"pickerSmallSize", @"pickerLargeSize"};

Rgb widen(Rgb8 c) { return {c[0] / 255.0, c[1] / 255.0, c[2] / 255.0}; }
Rgb8 narrow(Rgb c) { return {uint8_t(std::lround(c.r * 255)), uint8_t(std::lround(c.g * 255)), uint8_t(std::lround(c.b * 255))}; }
double turn(double hue) { return hue / (2 * M_PI) - std::floor(hue / (2 * M_PI)); }

}  // namespace

@interface CSPMTPickerContent : NSView
@end
@implementation CSPMTPickerContent
- (void)drawRect:(NSRect)dirty {
    [look::panel(self) setFill];
    NSRectFill(dirty);
}
@end

@interface CSPMTPicker : NSObject <NSWindowDelegate>
- (instancetype)initWith:(CspColour)csp;
- (void)setVisible:(bool)visible;
- (void)applyLanguage;
- (void)applyGrey;
- (void)pressed:(NSEvent*)event;
@end

@implementation CSPMTPicker {
    std::optional<CspColour> _csp;
    std::optional<CspColour::State> _seen;
    Tone _wanted;  // keeps the chroma asked for while lightness passes values that cannot show it
    Rgb _mixFrom, _mixTo;
    double _mixAt;
    NSPanel* _panel;
    CSPMTColourPlane* _plane;
    CSPMTColourTrack *_light, *_chroma, *_hue, *_mix;
    NSArray<CSPMTColourTrack*>* _tracks;
    NSArray<NSTextField*>*_names, *_numbers;
    CSPMTIconButton *_grey, *_pin, *_size, *_paint, *_board;
    CSPMTWheelBoard* _wheel;
    CSPMTSwatchStrip* _strip;
    NSTimer* _timer;
}

- (instancetype)initWith:(CspColour)csp {
    if (!(self = [super init])) return nil;
    _csp = csp;
    _mixAt = -1;
    [self build];
    [self connect];
    [self applyLanguage];
    return self;
}

- (Tone)shown { return {_wanted.light, std::min(_wanted.chroma, maxChroma(_wanted.light, _wanted.hue)), _wanted.hue}; }

- (CSPMTIconButton*)button:(SEL)action {
    CSPMTIconButton* button = [CSPMTIconButton buttonWithImage:[NSImage new] target:self action:action];
    button.bordered = NO;
    button.refusesFirstResponder = YES;
    return button;
}

- (void)build {
    _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, layout::usual(false).w, layout::usual(false).h)
                                        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskNonactivatingPanel
                                          backing:NSBackingStoreBuffered
                                            defer:YES];
    _panel.releasedWhenClosed = NO;
    _panel.becomesKeyOnlyIfNeeded = YES;  // keys keep going to the canvas
    _panel.delegate = self;
    for (NSWindowButton unused : {NSWindowMiniaturizeButton, NSWindowZoomButton}) [_panel standardWindowButton:unused].hidden = YES;
    _panel.contentView = [CSPMTPickerContent new];

    _plane = [CSPMTColourPlane new];
    [_panel.contentView addSubview:_plane];
    NSMutableArray *names = [NSMutableArray array], *numbers = [NSMutableArray array], *tracks = [NSMutableArray array];
    for (int row = 0; row < kRows; ++row) {
        CSPMTColourTrack* track = [CSPMTColourTrack new];
        [_panel.contentView addSubview:track];
        [tracks addObject:track];
        [names addObject:look::label(_panel.contentView, false)];
        if (tracks.count < kRows) [numbers addObject:look::label(_panel.contentView, true)];
    }
    _tracks = tracks;
    _names = names;
    _numbers = numbers;
    _light = tracks[0], _chroma = tracks[1], _hue = tracks[2], _mix = tracks[3];
    _light->showsGrey = true;

    _grey = [self button:@selector(toggleGrey)];
    _pin = [self button:@selector(togglePin)];
    _size = [self button:@selector(toggleSize)];
    _paint = [self button:@selector(togglePaint)];
    [_panel.contentView addSubview:_paint];
    _board = [self button:@selector(toggleBoard)];
    _wheel = [CSPMTWheelBoard new];
    _strip = [CSPMTSwatchStrip new];
    [_panel.contentView addSubview:_wheel];
    [_panel.contentView addSubview:_strip];
    NSTitlebarAccessoryViewController* corner = [NSTitlebarAccessoryViewController new];
    corner.layoutAttribute = NSLayoutAttributeRight;
    NSArray<NSView*>* buttons = hasGrey() ? @[ _board, _grey, _size, _pin ] : @[ _board, _size, _pin ];
    corner.view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, buttons.count * kButton + 4, kButton)];
    for (NSUInteger i = 0; i < buttons.count; ++i) {
        buttons[i].frame = NSMakeRect(i * kButton, 0, kButton, kButton);
        [corner.view addSubview:buttons[i]];
    }
    [_panel addTitlebarAccessoryViewController:corner];
}

- (void)show:(NSString*)symbol name:(NSString*)name on:(NSButton*)button {
    button.image = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:name];
    button.toolTip = name;
    button.accessibilityLabel = name;
}

- (void)applyLanguage {
    _panel.title = say(@"取色器", @"Picker");
    NSArray<NSString*>* names = @[ say(@"明度", @"Light"), say(@"饱和度", @"Saturation"), say(@"色相", @"Hue"), say(@"混合", @"Mix") ];
    for (int row = 0; row < kRows; ++row) _names[row].stringValue = _tracks[row].accessibilityLabel = names[row];
    NSArray<NSString*>* purposes = @[
        say(@"更亮或更暗", @"Lighter or darker"), say(@"更鲜艳或更灰", @"More vivid or greyer"),
        say(@"换颜色，明暗不变", @"Another hue, same light"), say(@"主色和副色之间", @"Between main and sub colour")
    ];
    for (int row = 0; row < kRows; ++row) _names[row].toolTip = _tracks[row].toolTip = purposes[row];
    [self applyGrey];
    [self applyPin];
    [self applyPaint];
    [_strip applyLanguage];
    [self applySize];
}

- (void)toggleGrey { choose("grey", !isOn("grey", false)); }

- (void)applyGrey {
    _grey.lit = isOn("grey", false);
    [self show:@"circle.lefthalf.filled" name:_grey.lit ? say(@"看彩色", @"Show colours") : say(@"看灰度", @"Show greys") on:_grey];
}

- (void)togglePin {
    [settingsStore() setBool:![settingsStore() boolForKey:kUnpinned] forKey:kUnpinned];
    [self applyPin];
}

// Pinned: above every CSP window, and out of the way while another app is in use.
- (void)applyPin {
    const bool pinned = ![settingsStore() boolForKey:kUnpinned];
    _panel.level = pinned ? NSFloatingWindowLevel : NSNormalWindowLevel;
    _panel.hidesOnDeactivate = pinned;
    [self show:pinned ? @"pin.fill" : @"pin" name:pinned ? say(@"取消钉住", @"Unpin") : say(@"钉住", @"Pin") on:_pin];
}

- (Rgb)mixAt:(double)t { return [settingsStore() boolForKey:kPaint] ? mixPaint(_mixFrom, _mixTo, t) : mix(_mixFrom, _mixTo, t); }

- (void)togglePaint {
    [settingsStore() setBool:![settingsStore() boolForKey:kPaint] forKey:kPaint];
    [self applyPaint];
    _mixAt < 0 ? [self redraw] : [self chooseMix:_mixAt];
}

- (void)applyPaint {
    _paint.lit = [settingsStore() boolForKey:kPaint];
    [self show:@"paintpalette" name:_paint.lit ? say(@"恢复普通混合", @"Mix evenly") : say(@"像颜料一样混合", @"Mix like paint") on:_paint];
}

- (void)toggleSize {
    [settingsStore() setBool:![settingsStore() boolForKey:kLarge] forKey:kLarge];
    [self applySize];
}

- (void)toggleBoard {
    [settingsStore() setBool:![settingsStore() boolForKey:kWheel] forKey:kWheel];
    [self applySize];
}

- (bool)large { return [settingsStore() boolForKey:kLarge]; }
- (bool)wheel { return [settingsStore() boolForKey:kWheel]; }
- (int)count { return self.wheel ? _wheel.count : kRows; }

// Small keeps the board, the lightness and, given the room, the swatches. Each of the two has a size of its own, which dragging an edge changes.
- (void)applySize {
    const bool large = self.large, wheel = self.wheel;
    _plane.hidden = wheel;
    _wheel.hidden = !wheel;
    for (int row = 0; row < kRows; ++row) {
        const bool hidden = large ? wheel : row > 0;
        _tracks[row].hidden = hidden;
        _names[row].hidden = !large || hidden;
        if (row < int(_numbers.count)) _numbers[row].hidden = !large || hidden;
    }
    _paint.hidden = !large || wheel;
    _panel.titleVisibility = !large || hasParts() ? NSWindowTitleHidden : NSWindowTitleVisible;  // the buttons need the room
    _board.image = wheel ? look::planeIcon() : look::wheelIcon();
    _board.toolTip = _board.accessibilityLabel = wheel ? say(@"换成明度色盘", @"Same-light colours") : say(@"换成色环", @"Colour wheel");
    [self show:large ? @"arrow.down.right.and.arrow.up.left" : @"arrow.up.left.and.arrow.down.right" name:large ? say(@"缩小", @"Shrink") : say(@"展开", @"Expand") on:_size];
    [self restoreSize];
    [self arrange];
}

- (void)arrange {
    const bool large = self.large;
    const NSSize size = _panel.contentView.frame.size;
    const layout::Parts parts = layout::arrange({size.width, size.height}, large, self.wheel, self.count);
    const layout::Box& all = parts.sliders;
    const CGFloat label = !large ? 0 : inChinese() ? kLabel : kEnglishLabel, number = large ? kNumber : 0;
    _plane.frame = look::rect(parts.board);
    [_wheel fit:parts large:large];
    _strip.hidden = parts.swatchRows == 0;
    if (parts.swatchRows) [_strip fit:parts];
    for (int row = 0; row < (large ? kRows : 1); ++row) {
        const CGFloat y = all.y + all.h - (row + 1) * parts.row;
        _tracks[row].frame = NSMakeRect(all.x + label, y, all.w - label - number, parts.row);
        look::put(_names[row], NSMakeRect(all.x, y, label, parts.row));
        if (row < int(_numbers.count)) look::put(_numbers[row], NSMakeRect(all.x + all.w - kNumber, y, kNumber, parts.row));
        if (row == kRows - 1) _paint.frame = NSMakeRect(all.x + all.w - kButton, y + (parts.row - kButton) / 2, kButton, kButton);
    }
    _panel.contentView.needsDisplay = YES;
}

// The title bar stays where it is, unless the window would leave the screen.
- (void)restoreSize {
    const bool large = self.large;
    NSScreen* screen = _panel.screen ?: NSScreen.mainScreen;
    const NSSize saved = NSSizeFromString([settingsStore() stringForKey:kSizes[large]] ?: @""), room = [_panel contentRectForFrameRect:screen.visibleFrame].size;
    const layout::Size content = layout::fitted({saved.width, saved.height}, large, {room.width, room.height}, self.wheel, self.count);
    const NSRect old = _panel.frame;
    const NSSize size = [_panel frameRectForContentRect:NSMakeRect(0, 0, content.w, content.h)].size;
    const NSRect frame = {NSMakePoint(old.origin.x, NSMaxY(old) - size.height), size};
    _panel.contentMinSize = NSMakeSize(layout::leastWidth(large), layout::leastHeight(large, INFINITY, self.wheel, self.count));
    [_panel setFrame:{[self keep:frame on:screen], size} display:NO];
}

- (void)connect {
    __weak CSPMTPicker* weak = self;
    _plane->onPick = [weak](double chroma, double hue) { [weak choose:{weak.shown.light, chroma, hue}]; };
    _light->colourAt = [weak](double t) {
        CSPMTPicker* me = weak;
        return toRgb({t * 100, std::min(me->_wanted.chroma, maxChroma(t * 100, me->_wanted.hue)), me->_wanted.hue});
    };
    _light->onPick = [weak](double t) { CSPMTPicker* me = weak; [me choose:{t * 100, me->_wanted.chroma, me->_wanted.hue}]; };
    _chroma->colourAt = [weak](double t) { const Tone s = weak.shown; return toRgb({s.light, t * maxChroma(s.light, s.hue), s.hue}); };
    _chroma->onPick = [weak](double t) { const Tone s = weak.shown; [weak choose:{s.light, t * maxChroma(s.light, s.hue), s.hue}]; };
    _hue->colourAt = [weak](double t) {
        CSPMTPicker* me = weak;
        const double hue = t * 2 * M_PI;
        return toRgb({me->_wanted.light, std::min(me->_wanted.chroma, maxChroma(me->_wanted.light, hue)), hue});
    };
    _hue->onPick = [weak](double t) { CSPMTPicker* me = weak; [me choose:{me->_wanted.light, me->_wanted.chroma, t * 2 * M_PI}]; };
    _mix->colourAt = [weak](double t) { return [weak mixAt:t]; };
    _mix->onPick = [weak](double t) { [weak chooseMix:t]; };
    _wheel->onPick = _strip->onPick = [weak](Rgb c) { [weak chooseRgb:c]; };
    _wheel->onCount = [weak] { [weak applySize]; };
}

- (void)choose:(Tone)tone {
    _wanted = tone;
    if ([self send:toRgb(self.shown)]) [self chosen];
}

- (void)chooseRgb:(Rgb)colour {
    if (![self send:colour]) return;
    [self take:colour];
    [self chosen];
}

- (void)chosen {
    _mixFrom = widen(_seen->main);
    _mixTo = widen(_seen->sub);
    _mixAt = -1;
    [self redraw];
}

// Pressing on a canvas is taken as painting with the colour in use.
- (void)pressed:(NSEvent*)event {
    if (!_timer || !isOnCanvas(event)) return;
    const auto used = _csp->read();
    if (used && used->index >= 0) [_strip painted:widen(used->index ? used->sub : used->main)];
}

// The two ends stay put while mixing, although the colour in use is one of them.
- (void)chooseMix:(double)t {
    const Rgb c = [self mixAt:t];
    if (![self send:c]) return;
    [self take:c];
    _mixAt = t;
    [self redraw];
}

- (bool)send:(Rgb)colour {
    const bool taken = _csp->write(narrow(colour));
    _seen = _csp->read();
    if (!taken) [self adopt];
    return taken && _seen;
}

- (void)take:(Rgb)colour {
    const Tone t = toTone(colour);
    _wanted = {t.light, t.chroma, t.chroma < kNeutral ? _wanted.hue : t.hue};
}

- (void)adopt {
    if (!_seen) return;
    _mixFrom = widen(_seen->main);
    _mixTo = widen(_seen->sub);
    _mixAt = -1;
    if (_seen->index >= 0) [self take:_seen->index ? _mixTo : _mixFrom];
    [self redraw];
}

- (void)poll {
    if (!_panel.visible) return;
    const auto now = _csp->read();
    if (now == _seen) return;
    _seen = now;
    [self adopt];
}

- (void)redraw {
    const Tone s = self.shown;
    const double most = maxChroma(s.light, s.hue);
    _plane->tone = s;
    _light->position = s.light / 100;
    _chroma->position = most > 0 ? s.chroma / most : 0;
    _hue->position = turn(s.hue);
    _mix->position = _mixAt;
    const double values[] = {s.light, _chroma->position * 100, _hue->position * 360};
    for (int i = 0; i < 3; ++i) _numbers[i].stringValue = [NSString stringWithFormat:@"%ld", std::lround(values[i])];
    _plane.needsDisplay = YES;
    const Rgb inUse = _seen && _seen->index >= 0 ? widen(_seen->index ? _seen->sub : _seen->main) : toRgb(s);
    [_wheel show:inUse];
    [_strip show:inUse];
    for (CSPMTColourTrack* track in _tracks) [track refresh];
}

// Where it was, moved only as far as it takes to be on the screen in full.
- (void)place {
    NSString* saved = [settingsStore() stringForKey:kOrigin];
    NSRect frame = _panel.frame;
    if (saved) frame.origin = NSPointFromString(saved);
    for (NSScreen* screen in NSScreen.screens)
        if (saved && NSIntersectsRect(screen.visibleFrame, frame)) return [_panel setFrameOrigin:[self keep:frame on:screen]];
    [_panel center];
}

- (NSPoint)keep:(NSRect)frame on:(NSScreen*)screen {
    const NSRect visible = screen.visibleFrame;
    return {std::max(std::min(frame.origin.x, NSMaxX(visible) - frame.size.width), NSMinX(visible)),
            std::max(std::min(frame.origin.y, NSMaxY(visible) - frame.size.height), NSMinY(visible))};
}

- (void)setVisible:(bool)visible {
    if (visible == bool(_timer)) return;
    if (!visible) {
        [_timer invalidate];
        _timer = nil;
        [_panel orderOut:nil];
        [_plane rest];
        return [_wheel rest];
    }
    __weak CSPMTPicker* weak = self;
    _timer = [NSTimer timerWithTimeInterval:kPoll repeats:YES block:^(NSTimer*) { [weak poll]; }];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    [self place];
    _seen = _csp->read();
    [self adopt];
    [_panel orderFront:nil];
}

- (void)windowDidMove:(NSNotification*)note {
    if (_timer) [settingsStore() setObject:NSStringFromPoint(_panel.frame.origin) forKey:kOrigin];  // not while it is being built
}
- (void)windowDidResize:(NSNotification*)note { [self arrange]; }
// A narrow window has to be higher than a wide one.
- (NSSize)windowWillResize:(NSWindow*)window toSize:(NSSize)size {
    const NSSize content = [window contentRectForFrameRect:{NSZeroPoint, size}].size;
    const CGFloat least = std::ceil(layout::leastHeight(self.large, content.width, self.wheel, self.count));
    return NSMakeSize(size.width, size.height + std::max(0.0, least - content.height));
}
- (void)windowDidEndLiveResize:(NSNotification*)note {
    [self arrange];
    [settingsStore() setObject:NSStringFromSize(_panel.contentView.frame.size) forKey:kSizes[self.large]];
    [self windowDidMove:note];
}
- (BOOL)windowShouldZoom:(NSWindow*)window toFrame:(NSRect)frame { return NO; }  // a double click on the title bar
- (BOOL)windowShouldClose:(NSWindow*)window { return choose("picker", false), NO; }
@end

namespace turbo {

static CSPMTPicker* picker = nil;

void notePress(NSEvent* event) { [picker pressed:event]; }

void showPicker(bool visible, const mach_header_64* image) {
    static bool chinese = inChinese();
    if (!visible && !picker) return;
    // CSP's windows do not exist yet while plug-ins are loaded.
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!picker) {
            const auto csp = CspColour::in(image);
            if (!csp) return logf("no colour picker for this CSP build");
            picker = [[CSPMTPicker alloc] initWith:*csp];
        }
        if (chinese != inChinese()) {
            chinese = !chinese;
            [picker applyLanguage];
        }
        [picker applyGrey];
        [picker setVisible:visible];
    });
}

}  // namespace turbo
