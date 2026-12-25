#include "picker_more.h"

#include <algorithm>
#include <cmath>

#include "language.h"

using namespace turbo;
using namespace turbo::look;

namespace {

constexpr CGFloat kIcon = 15, kRow = layout::kRow, kTrack = layout::kTrack, kLetter = 18, kNumber = 30, kGap = 3;
constexpr int kRows = layout::kWheelRows;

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

- (NSPoint)pointOf:(Spot)s { return NSMakePoint(s.x * self.bounds.size.width, s.y * self.bounds.size.height); }

- (void)viewDidEndLiveResize {
    [super viewDidEndLiveResize];
    self.needsDisplay = YES;
}

- (void)preparePictures {
    const int side = pictureSide(self, self.bounds.size.width, _side);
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
    picture.draw(self.bounds);
    [NSGraphicsContext restoreGraphicsState];
    [edge(self) setStroke];
    [path stroke];
}

- (void)drawRect:(NSRect)dirty {
    [self preparePictures];
    const CGFloat width = self.bounds.size.width, hole = width * (kRingOutside - kRingInside);
    NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(self.bounds, 0.5, 0.5)];
    [ring appendBezierPathWithOvalInRect:NSInsetRect(self.bounds, hole, hole)];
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
    return {p.x / self.bounds.size.width, p.y / self.bounds.size.height};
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
    [self connect];
    return self;
}

- (void)fit:(NSRect)frame large:(bool)large {
    self.frame = frame;
    const CGFloat width = frame.size.width;
    _wheel.frame = rect(large ? layout::wheelAbove({width, frame.size.height}) : layout::square({0, 0, width, frame.size.height}));
    [self hideRows:!large];
    if (!large) return;
    for (int row = 0; row < kRows; ++row) {
        const CGFloat y = (kRows - 1 - row) * kRow;
        _tracks[row].frame = NSMakeRect(kLetter, y + (kRow - kTrack) / 2, width - kLetter - kNumber, kTrack);
        put(_names[row], NSMakeRect(0, y, kLetter, kRow));
        put(_numbers[row], NSMakeRect(width - kNumber, y, kNumber, kRow));
    }
}

- (void)rest { [_wheel rest]; }

- (void)hideRows:(BOOL)hidden {
    for (NSArray<NSView*>* column in @[ _names, _tracks, _numbers ])
        for (NSView* view in column) view.hidden = hidden;
}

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
    const CGFloat width = (self.bounds.size.width + kGap) / kSwatchColumns, height = (self.bounds.size.height + kGap) / kSwatchRows;
    const int column = int(i) % kSwatchColumns, row = int(i) / kSwatchColumns;
    const CGFloat left = std::round(column * width);
    return NSMakeRect(left, (kSwatchRows - 1 - row) * height, std::round((column + 1) * width) - left - kGap, height - kGap);
}

- (void)drawRect:(NSRect)dirty {
    for (size_t i = 0; i < kSwatches; ++i) {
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
    for (size_t i = 0; i < colours.size(); ++i)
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
