#include "picker.h"

#include <algorithm>
#include <cmath>

#include "csp_colour.h"
#include "language.h"
#include "log.h"
#include "picker_views.h"
#include "settings.h"

using namespace turbo;

namespace {

constexpr CGFloat kMargin = 10, kSide = 244, kSmallSide = 150, kRow = 26, kTrack = 20, kLabel = 34, kEnglishLabel = 48, kNumber = 30, kButton = 26;
constexpr int kRows = 4;
constexpr NSTimeInterval kPoll = 1.0 / 15;
constexpr double kNeutral = 0.002;  // below this chroma a colour has no hue of its own
NSString *const kOrigin = @"pickerOrigin", *const kUnpinned = @"pickerUnpinned", *const kLarge = @"pickerLarge";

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
    CSPMTIconButton *_grey, *_pin, *_size;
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

- (NSTextField*)text:(NSString*)string number:(bool)number {
    NSTextField* field = [NSTextField labelWithString:string];
    field.font = number ? [NSFont monospacedDigitSystemFontOfSize:11 weight:NSFontWeightRegular] : [NSFont systemFontOfSize:12];
    field.alignment = number ? NSTextAlignmentRight : NSTextAlignmentLeft;
    [_panel.contentView addSubview:field];
    return field;
}

- (CSPMTIconButton*)button:(SEL)action {
    CSPMTIconButton* button = [CSPMTIconButton buttonWithImage:[NSImage new] target:self action:action];
    button.bordered = NO;
    button.refusesFirstResponder = YES;
    return button;
}

- (void)build {
    _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, kSide, kSide)
                                        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskNonactivatingPanel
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
        [names addObject:[self text:@"" number:false]];
        if (tracks.count < kRows) [numbers addObject:[self text:@"" number:true]];
    }
    _tracks = tracks;
    _names = names;
    _numbers = numbers;
    _light = tracks[0], _chroma = tracks[1], _hue = tracks[2], _mix = tracks[3];
    _light->showsGrey = true;

    _grey = [self button:@selector(toggleGrey)];
    _pin = [self button:@selector(togglePin)];
    _size = [self button:@selector(toggleSize)];
    NSTitlebarAccessoryViewController* corner = [NSTitlebarAccessoryViewController new];
    corner.layoutAttribute = NSLayoutAttributeRight;
    corner.view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 3 * kButton + 4, kButton)];
    _grey.frame = NSMakeRect(0, 0, kButton, kButton);
    _size.frame = NSMakeRect(kButton, 0, kButton, kButton);
    _pin.frame = NSMakeRect(2 * kButton, 0, kButton, kButton);
    [corner.view addSubview:_grey];
    [corner.view addSubview:_size];
    [corner.view addSubview:_pin];
    [_panel addTitlebarAccessoryViewController:corner];
}

- (void)show:(NSString*)symbol name:(NSString*)name on:(NSButton*)button {
    button.image = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:name];
    button.toolTip = name;
    button.accessibilityLabel = name;
}

- (void)applyLanguage {
    _panel.title = say(@"取色器", @"Picker");
    NSArray<NSString*>* names = @[ say(@"明度", @"Light"), say(@"彩度", @"Chroma"), say(@"色相", @"Hue"), say(@"混合", @"Mix") ];
    for (int row = 0; row < kRows; ++row) _names[row].stringValue = _tracks[row].accessibilityLabel = names[row];
    NSArray<NSString*>* purposes = @[
        say(@"更亮或更暗", @"Lighter or darker"), say(@"更鲜艳或更灰", @"More vivid or greyer"),
        say(@"换颜色，明暗不变", @"Another hue, same light"), say(@"主色和副色之间", @"Between main and sub colour")
    ];
    for (int row = 0; row < kRows; ++row) _names[row].toolTip = _tracks[row].toolTip = purposes[row];
    [self applyGrey];
    [self applyPin];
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

- (void)toggleSize {
    [settingsStore() setBool:![settingsStore() boolForKey:kLarge] forKey:kLarge];
    [self applySize];
}

// Small keeps the plane and the lightness slider only.
- (void)applySize {
    const bool small = ![settingsStore() boolForKey:kLarge];
    const CGFloat side = small ? kSmallSide : kSide;
    const int rows = small ? 1 : kRows;
    const NSRect old = _panel.frame, frame = [_panel frameRectForContentRect:NSMakeRect(0, 0, side + 2 * kMargin, side + kMargin + rows * kRow + kMargin / 2)];
    [_panel setFrame:NSMakeRect(old.origin.x, NSMaxY(old) - frame.size.height, frame.size.width, frame.size.height) display:NO];
    _plane.frame = NSMakeRect(kMargin, kMargin / 2 + rows * kRow + kMargin / 2, side, side);
    for (int row = 0; row < kRows; ++row) {
        const bool visible = row < rows, numbered = !small && row < int(_numbers.count);
        const CGFloat y = kMargin / 2 + (rows - 1 - row) * kRow, label = small ? 0 : inChinese() ? kLabel : kEnglishLabel;
        _tracks[row].hidden = !visible;
        _tracks[row].frame = NSMakeRect(kMargin + label, y + (kRow - kTrack) / 2, side - label - (numbered ? kNumber : 0), kTrack);
        [self put:_names[row] x:kMargin y:y width:label visible:!small];
        if (row < int(_numbers.count)) [self put:_numbers[row] x:kMargin + side - kNumber y:y width:kNumber visible:numbered];
    }
    [self show:small ? @"arrow.up.left.and.arrow.down.right" : @"arrow.down.right.and.arrow.up.left" name:small ? say(@"展开", @"Expand") : say(@"缩小", @"Shrink") on:_size];
    _panel.contentView.needsDisplay = YES;
}

- (void)put:(NSTextField*)field x:(CGFloat)x y:(CGFloat)y width:(CGFloat)width visible:(bool)visible {
    const CGFloat height = field.intrinsicContentSize.height;
    field.hidden = !visible;
    field.frame = NSMakeRect(x, y + std::round((kRow - height) / 2), width, height);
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
    _mix->colourAt = [weak](double t) { CSPMTPicker* me = weak; return mix(me->_mixFrom, me->_mixTo, t); };
    _mix->onPick = [weak](double t) { [weak chooseMix:t]; };
}

- (void)choose:(Tone)tone {
    _wanted = tone;
    if (![self send:toRgb(self.shown)]) return;
    _mixFrom = widen(_seen->main);
    _mixTo = widen(_seen->sub);
    _mixAt = -1;
    [self redraw];
}

// The two ends stay put while mixing, although the colour in use is one of them.
- (void)chooseMix:(double)t {
    const Rgb c = mix(_mixFrom, _mixTo, t);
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
    for (NSTextField* field in [_names arrayByAddingObjectsFromArray:_numbers]) field.textColor = look::text(field);
    _plane.needsDisplay = YES;
    for (NSView* track in _tracks) track.needsDisplay = YES;
}

- (void)place {
    NSString* saved = [settingsStore() stringForKey:kOrigin];
    NSRect frame = _panel.frame;
    if (saved) frame.origin = NSPointFromString(saved);
    for (NSScreen* screen in NSScreen.screens)
        if (saved && NSContainsRect(screen.visibleFrame, frame)) return [_panel setFrameOrigin:frame.origin];
    [_panel center];
}

- (void)setVisible:(bool)visible {
    if (visible == bool(_timer)) return;
    if (!visible) {
        [_timer invalidate];
        _timer = nil;
        return [_panel orderOut:nil];
    }
    __weak CSPMTPicker* weak = self;
    _timer = [NSTimer timerWithTimeInterval:kPoll repeats:YES block:^(NSTimer*) { [weak poll]; }];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    [self place];
    _seen = _csp->read();
    [self adopt];
    [_panel orderFront:nil];
}

- (void)windowDidMove:(NSNotification*)note { [settingsStore() setObject:NSStringFromPoint(_panel.frame.origin) forKey:kOrigin]; }
- (BOOL)windowShouldClose:(NSWindow*)window { return choose("picker", false), NO; }
@end

namespace turbo {

void showPicker(bool visible, const mach_header_64* image) {
    static CSPMTPicker* picker = nil;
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
