#include "picker_more.h"

#include <algorithm>
#include <cmath>

#include "language.h"
#include "settings.h"

using namespace turbo;
using namespace turbo::look;

namespace {

constexpr CGFloat kIcon = 15, kLetter = 18, kNumber = 30, kGap = layout::kSwatchGap, kGroup = 40, kGroupHigh = 22;
constexpr CGFloat kInset = 2;  // the mark on the ring is wider than a small ring
constexpr int kGroups = 2, kEach = 3, kRows = kGroups * kEach;
NSString *const kGroupNames[] = {@"HSV", @"RGB"}, *const kGroupKeys[] = {@"pickerHideHSV", @"pickerShowRGB"};

bool chosen(int group) { return [settingsStore() boolForKey:kGroupKeys[group]] == (group == 1); }
void turnOver(int group) { [settingsStore() setBool:![settingsStore() boolForKey:kGroupKeys[group]] forKey:kGroupKeys[group]]; }

bool same(Rgb a, Rgb b) { return std::max({std::fabs(a.r - b.r), std::fabs(a.g - b.g), std::fabs(a.b - b.b)}) < 0.51 / 255; }

// An outline in the weight of the system's symbols, which have none for these two.
NSImage* icon(void (^drawOutline)(NSBezierPath*)) {
    NSImage* image = [NSImage imageWithSize:NSMakeSize(kIcon, kIcon) flipped:NO drawingHandler:^BOOL(NSRect) {
        NSBezierPath* path = [NSBezierPath bezierPath];
        path.lineWidth = 1.2;
        path.lineJoinStyle = NSLineJoinStyleRound;
        drawOutline(path);
        [path stroke];
        return YES;
    }];
    [image setTemplate:YES];
    return image;
}

}  // namespace

namespace turbo::look {
NSImage* wheelIcon() {
    return icon(^(NSBezierPath* path) {
        [path appendBezierPathWithOvalInRect:NSMakeRect(1, 1, 13, 13)];
        [path appendBezierPathWithOvalInRect:NSMakeRect(4.5, 4.5, 6, 6)];
    });
}
NSImage* planeIcon() {
    return icon(^(NSBezierPath* path) {
        [path appendBezierPathWithRoundedRect:NSMakeRect(1.5, 1.5, 12, 12) xRadius:2 yRadius:2];
        [path appendBezierPathWithOvalInRect:NSMakeRect(7.5, 4, 3.5, 3.5)];
    });
}
}  // namespace turbo::look

@implementation CSPMTColourWheel {
    Painted _ring, _triangle;
    int _side;
    double _drawn;
    bool _turning;
}

- (void)rest {
    _ring.clear();
    _triangle.clear();
    _side = 0;
}
- (void)viewDidHide {
    [super viewDidHide];
    [self rest];
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (NSRect)disc { return NSInsetRect(self.bounds, kInset, kInset); }
- (NSPoint)pointOf:(Spot)s {
    const NSRect disc = self.disc;
    return NSMakePoint(disc.origin.x + s.x * disc.size.width, disc.origin.y + s.y * disc.size.height);
}

- (void)viewDidEndLiveResize {
    [super viewDidEndLiveResize];
    self.needsDisplay = YES;
}

- (void)preparePictures {
    const int side = pictureSide(self, self.disc.size.width, _side);
    if (side != _side) {
        _side = side;
        _ring.make(side, side, [&](uint8_t* rgba) { drawRing(side, rgba); });
        _drawn = -1;
    }
    if (_drawn == colour.h) return;
    _triangle.make(side, side, [&](uint8_t* rgba) { drawTriangle(colour.h, side, rgba); });
    _drawn = colour.h;
}

- (void)fill:(const Painted&)picture inside:(NSBezierPath*)path {
    [NSGraphicsContext saveGraphicsState];
    [path addClip];
    picture.draw(self.disc);
    [NSGraphicsContext restoreGraphicsState];
    [edge(self) setStroke];
    [path stroke];
}

- (void)drawRect:(NSRect)dirty {
    [self preparePictures];
    const NSRect disc = self.disc;
    const CGFloat hole = disc.size.width * (kRingOutside - kRingInside);
    NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(disc, 0.5, 0.5)];
    [ring appendBezierPathWithOvalInRect:NSInsetRect(disc, hole, hole)];
    ring.windingRule = NSWindingRuleEvenOdd;
    [self fill:_ring inside:ring];

    const Corners c = triangle();
    NSBezierPath* tints = [NSBezierPath bezierPath];
    [tints moveToPoint:[self pointOf:c.full]];
    [tints lineToPoint:[self pointOf:c.white]];
    [tints lineToPoint:[self pointOf:c.black]];
    [tints closePath];
    tints.lineJoinStyle = NSLineJoinStyleRound;
    [self fill:_triangle inside:tints];

    mark([self pointOf:ringSpot(colour.h)], rgbOf(Hsv{colour.h, 1, 1}));
    mark([self pointOf:spotOf(colour)], rgbOf(colour));
}

- (Spot)spotOf:(NSEvent*)event {
    const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    const NSRect disc = self.disc;
    return {(p.x - disc.origin.x) / disc.size.width, (p.y - disc.origin.y) / disc.size.height};
}

- (void)pick:(Spot)spot { onPick(_turning ? Hsv{ringHueAt(spot), colour.s, colour.v} : triangleAt(spot, colour.h)); }

// A drag stays with the part it began on.
- (void)mouseDown:(NSEvent*)event {
    const Spot spot = [self spotOf:event];
    _turning = onRing(spot);
    [self pick:spot];
}
- (void)mouseDragged:(NSEvent*)event { [self pick:[self spotOf:event]]; }
@end

@implementation CSPMTWheelBoard {
    Hsv _hsv;
    Rgb _rgb;
    CSPMTColourWheel* _wheel;
    NSArray<CSPMTColourTrack*>* _tracks;
    NSArray<NSTextField*>*_names, *_numbers;
    NSArray<CSPMTIconButton*>* _groups;
}

- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _wheel = [CSPMTColourWheel new];
    [self addSubview:_wheel];
    NSMutableArray *names = [NSMutableArray array], *numbers = [NSMutableArray array], *tracks = [NSMutableArray array];
    NSArray<NSString*>* letters = @[ @"H", @"S", @"V", @"R", @"G", @"B" ];
    for (int row = 0; row < kRows; ++row) {
        CSPMTColourTrack* track = [CSPMTColourTrack new];
        track.accessibilityLabel = letters[row];
        [self addSubview:track];
        [tracks addObject:track];
        [names addObject:label(self, false)];
        [numbers addObject:label(self, true)];
        [names[row] setStringValue:letters[row]];
    }
    _tracks = tracks;
    _names = names;
    _numbers = numbers;
    NSMutableArray* groups = [NSMutableArray array];
    for (int group = 0; group < kGroups; ++group) {
        CSPMTIconButton* button = [CSPMTIconButton buttonWithTitle:kGroupNames[group] target:self action:@selector(toggleGroup:)];
        button.tag = group;
        button.bordered = NO;
        button.refusesFirstResponder = YES;
        button.font = [NSFont systemFontOfSize:12];
        [self addSubview:button];
        [groups addObject:button];
    }
    _groups = groups;
    [self connect];
    [self applyGroups];
    return self;
}

- (NSView*)hitTest:(NSPoint)point {
    NSView* hit = [super hitTest:point];
    return hit == self ? nil : hit;
}

- (int)count { return (chosen(0) + chosen(1)) * kEach; }

- (void)applyGroups {
    for (CSPMTIconButton* button in _groups) {
        button.lit = chosen(int(button.tag));
        button.alphaValue = button.lit ? 1 : 0.6;
        button.accessibilityValue = @(button.lit);
    }
}

- (void)toggleGroup:(NSButton*)button {
    turnOver(int(button.tag));
    [self applyGroups];
    onCount();
}

- (void)fit:(const layout::Parts&)parts large:(bool)large {
    self.frame = self.superview.bounds;
    _wheel.frame = rect(layout::square(parts.board));
    for (CSPMTIconButton* button in _groups) {
        button.hidden = !large;
        button.frame = NSMakeRect(parts.choice.x + button.tag * (kGroup + 4), parts.choice.y + (parts.choice.h - kGroupHigh) / 2, kGroup, kGroupHigh);
    }
    const layout::Box& all = parts.sliders;
    CGFloat y = all.y + all.h;
    for (int row = 0; row < kRows; ++row) {
        const bool shown = large && chosen(row / kEach);
        for (NSView* view in @[ _names[row], _tracks[row], _numbers[row] ]) view.hidden = !shown;
        if (!shown) continue;
        y -= parts.row;
        _tracks[row].frame = NSMakeRect(all.x + kLetter, y, all.w - kLetter - kNumber, parts.row);
        put(_names[row], NSMakeRect(all.x, y, kLetter, parts.row));
        put(_numbers[row], NSMakeRect(all.x + all.w - kNumber, y, kNumber, parts.row));
    }
}

- (void)rest { [_wheel rest]; }

- (Hsv)hsvWith:(double)t at:(int)row { return {row == 0 ? t : _hsv.h, row == 1 ? t : _hsv.s, row == 2 ? t : _hsv.v}; }
- (Rgb)rgbWith:(double)t at:(int)row { return {row == 0 ? t : _rgb.r, row == 1 ? t : _rgb.g, row == 2 ? t : _rgb.b}; }

- (void)connect {
    __weak CSPMTWheelBoard* weak = self;
    _wheel->onPick = [weak](Hsv c) { [weak choose:c]; };
    for (int row = 0; row < 3; ++row) {
        _tracks[row]->colourAt = [weak, row](double t) { return rgbOf([weak hsvWith:t at:row]); };
        _tracks[row]->onPick = [weak, row](double t) { [weak choose:[weak hsvWith:t at:row]]; };
        _tracks[row + 3]->colourAt = [weak, row](double t) { return [weak rgbWith:t at:row]; };
        _tracks[row + 3]->onPick = [weak, row](double t) { CSPMTWheelBoard* me = weak; me->onPick([me rgbWith:t at:row]); };
    }
}

// Hue and saturation are kept here, since a grey or black in CSP has lost them.
- (void)choose:(Hsv)c {
    _hsv = c;
    onPick(rgbOf(c));
}

- (void)show:(Rgb)c {
    if (!same(rgbOf(_hsv), c)) _hsv = hsvOf(c, _hsv);
    _rgb = c;
    _wheel->colour = _hsv;
    _wheel.needsDisplay = YES;
    const double positions[] = {_hsv.h, _hsv.s, _hsv.v, c.r, c.g, c.b}, scales[] = {360, 100, 100, 255, 255, 255};
    for (int row = 0; row < kRows; ++row) {
        _tracks[row]->position = positions[row];
        [_tracks[row] refresh];
        _numbers[row].stringValue = [NSString stringWithFormat:@"%ld", std::lround(positions[row] * scales[row])];
    }
}
@end

@implementation CSPMTSwatches {
    size_t _clicked;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (NSRect)cell:(size_t)i {
    const CGFloat width = (self.bounds.size.width + kGap) / columns, height = (self.bounds.size.height + kGap) / rows;
    const int column = int(i) % columns, row = int(i) / columns;
    const CGFloat left = std::round(column * width), bottom = std::round((rows - 1 - row) * height);
    return NSMakeRect(left, bottom, std::round((column + 1) * width) - left - kGap, std::round((rows - row) * height) - bottom - kGap);
}

- (size_t)room { return std::min(size_t(columns * rows), kMostSwatches); }

- (void)drawRect:(NSRect)dirty {
    for (size_t i = 0; i < self.room; ++i) {
        NSBezierPath* box = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect([self cell:i], 0.5, 0.5) xRadius:kRadius - 1 yRadius:kRadius - 1];
        const bool used = i < colours.size();
        [used ? look::colour(colours[i]) : well(self) setFill];
        [box fill];
        if (!used) continue;
        [edge(self) setStroke];
        [box stroke];
    }
}

- (size_t)at:(NSEvent*)event {
    const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    for (size_t i = 0; i < std::min(self.room, colours.size()); ++i)
        if (NSPointInRect(p, NSInsetRect([self cell:i], -kGap / 2, -kGap / 2))) return i;
    return colours.size();
}

- (void)mouseDown:(NSEvent*)event {
    const size_t i = [self at:event];
    if (i < colours.size()) onPick(Rgb(colours[i]));
}

- (NSMenu*)menuForEvent:(NSEvent*)event {
    _clicked = [self at:event];
    if (!onRemove || _clicked >= colours.size()) return nil;
    NSMenu* menu = [NSMenu new];
    [menu addItemWithTitle:say(@"删除", @"Remove") action:@selector(remove) keyEquivalent:@""].target = self;
    return menu;
}
- (void)remove { onRemove(_clicked); }
@end
