#include "picker_views.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace turbo;
using namespace turbo::look;

namespace {

constexpr CGFloat kRing = 6, kThick = 8, kGrey = 3, kKnob = 5, kKnobHigh = 14;  // the row around a slider can be pressed too
constexpr int kSamples = 96, kHues = 540, kMostPixels = 488;  // the colours run so evenly that more would not show
constexpr double kStep = 0.01;

// CSP's own greys, as in app/Theme.swift.
bool isDark(NSAppearance* appearance) {
    return [[appearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]] isEqual:NSAppearanceNameDarkAqua];
}
NSColor* shade(NSAppearance* appearance, int light, int dark) { return [NSColor colorWithWhite:(isDark(appearance) ? dark : light) / 255.0 alpha:1]; }
NSColor* shade(NSView* view, int light, int dark) { return shade(view.effectiveAppearance, light, dark); }
NSColor* textIn(NSAppearance* appearance) { return shade(appearance, 0x2E, 0xE4); }
NSColor* selected(NSView* v) {
    return isDark(v.effectiveAppearance) ? colour({0x60 / 255.0, 0x6B / 255.0, 0x83 / 255.0}) : colour({0xA9 / 255.0, 0xB7 / 255.0, 0xD6 / 255.0});
}

double along(NSView* view, NSEvent* event, CGFloat inset) {
    const NSPoint p = [view convertPoint:event.locationInWindow fromView:nil];
    return std::clamp((p.x - inset) / (view.bounds.size.width - 2 * inset), 0.0, 1.0);
}

}  // namespace

@implementation CSPMTIconButton
- (void)setLit:(bool)lit {
    _lit = lit;
    self.contentTintColor = lit ? look::text(self) : nil;
    self.needsDisplay = YES;
}
- (BOOL)allowsVibrancy { return !_lit && super.allowsVibrancy; }  // the title bar would wash the steel blue out
- (void)drawRect:(NSRect)dirty {
    if (_lit) {
        [selected(self) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 2, 2) xRadius:kRadius yRadius:kRadius] fill];
    }
    [super drawRect:dirty];
}
@end

namespace turbo::look {
NSColor* panel(NSView* v) { return shade(v, 0xE2, 0x40); }
NSColor* text(NSView* v) { return textIn(v.effectiveAppearance); }
NSColor* well(NSView* v) { return shade(v, 0xCF, 0x34); }
NSColor* edge(NSView* v) { return shade(v, 0xA6, 0x70); }
NSColor* colour(Rgb c) { return [NSColor colorWithSRGBRed:c.r green:c.g blue:c.b alpha:1]; }

NSTextField* label(NSView* parent, bool number) {
    NSTextField* field = [NSTextField labelWithString:@""];
    field.font = number ? [NSFont monospacedDigitSystemFontOfSize:11 weight:NSFontWeightRegular] : [NSFont systemFontOfSize:12];
    field.alignment = number ? NSTextAlignmentRight : NSTextAlignmentLeft;
    field.textColor = [NSColor colorWithName:nil dynamicProvider:^NSColor*(NSAppearance* appearance) { return textIn(appearance); }];
    [parent addSubview:field];
    return field;
}

void put(NSTextField* field, NSRect row) {
    const CGFloat height = field.intrinsicContentSize.height;
    field.frame = NSMakeRect(row.origin.x, row.origin.y + std::round((row.size.height - height) / 2), row.size.width, height);
}

int pictureSide(NSView* view, CGFloat width, int drawn) {
    return drawn && view.inLiveResize ? drawn : std::clamp(int(std::lround(width * view.window.backingScaleFactor)), 1, kMostPixels);
}

void Painted::make(int width, int height, const std::function<void(uint8_t* rgba)>& fill) {
    static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    clear();
    const CFIndex size = CFIndex(width) * height * 4;
    CFMutableDataRef data = CFDataCreateMutable(nullptr, size);
    CFDataSetLength(data, size);
    fill(CFDataGetMutableBytePtr(data));
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    image_ = CGImageCreate(width, height, 8, 32, width * 4, space, CGBitmapInfo(kCGImageAlphaNoneSkipLast), provider, nullptr, true, kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CFRelease(data);
}

void Painted::clear() {
    CGImageRelease(image_);
    image_ = nullptr;
}

void Painted::draw(NSRect where) const {
    CGContextRef context = NSGraphicsContext.currentContext.CGContext;
    CGContextSetInterpolationQuality(context, kCGInterpolationMedium);
    CGContextDrawImage(context, where, image_);
}

void mark(NSPoint at, Rgb inside) {
    NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(at.x - kRing, at.y - kRing, 2 * kRing, 2 * kRing)];
    [colour(inside) setFill];
    [ring fill];
    ring.lineWidth = 3.5;
    [[NSColor colorWithWhite:0 alpha:0.6] setStroke];
    [ring stroke];
    ring.lineWidth = 1.5;
    [NSColor.whiteColor setStroke];
    [ring stroke];
}
}  // namespace turbo::look

@implementation CSPMTColourPlane {
    std::unique_ptr<Plane> _plane;
    Painted _picture;
    std::vector<Spot> _outline;
    int _side;
    double _drawn;
}

- (void)rest {
    _plane.reset();
    _picture.clear();
    _outline = {};
    _side = 0;
}
- (void)viewDidHide {
    [super viewDidHide];
    [self rest];
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (void)viewDidEndLiveResize {
    [super viewDidEndLiveResize];
    self.needsDisplay = YES;
}

- (NSRect)square { return rect(layout::square({0, 0, self.bounds.size.width, self.bounds.size.height})); }

- (NSPoint)place:(Spot)s in:(NSRect)square { return NSMakePoint(square.origin.x + s.x * square.size.width, square.origin.y + s.y * square.size.height); }
- (NSPoint)pointOf:(Tone)t { return [self place:spotOf(t.chroma, t.hue) in:self.square]; }

- (NSBezierPath*)outline {
    NSBezierPath* path = [NSBezierPath bezierPath];
    const NSRect square = self.square;
    for (const Spot& s : _outline) path.empty ? [path moveToPoint:[self place:s in:square]] : [path lineToPoint:[self place:s in:square]];
    [path closePath];
    return path;
}

- (void)preparePicture {
    const int side = pictureSide(self, self.square.size.width, _side);
    if (side != _side) {
        _side = side;
        _plane = std::make_unique<Plane>(side);
        _drawn = -1;
    }
    if (_drawn == tone.light) return;
    _picture.make(side, side, [&](uint8_t* rgba) { _plane->draw(tone.light, rgba); });
    _outline.clear();
    for (int i = 0; i < kHues; ++i) {
        const double hue = i * 2 * M_PI / kHues;
        _outline.push_back(spotOf(maxChroma(tone.light, hue), hue));
    }
    _drawn = tone.light;
}

- (void)drawRect:(NSRect)dirty {
    const NSRect frame = self.bounds;
    NSBezierPath* box = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(frame, 0.5, 0.5) xRadius:kRadius yRadius:kRadius];
    [well(self) setFill];
    [box fill];
    [self preparePicture];
    [NSGraphicsContext saveGraphicsState];
    [[self outline] addClip];
    _picture.draw(self.square);
    [NSGraphicsContext restoreGraphicsState];
    [edge(self) setStroke];
    [box stroke];

    NSColor* ink = [NSColor colorWithWhite:tone.light > 55 ? 0 : 1 alpha:0.7];
    const NSPoint grey = [self pointOf:{tone.light, 0, 0}], at = [self pointOf:tone];
    [ink setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(grey.x - 1.5, grey.y - 1.5, 3, 3)] fill];
    mark(at, toRgb(tone));
}

- (void)pick:(NSEvent*)event {
    const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    const NSRect square = self.square;
    const Tone t = toneAt({(p.x - square.origin.x) / square.size.width, (p.y - square.origin.y) / square.size.height}, tone.light);
    onPick(std::min(t.chroma, maxChroma(t.light, t.hue)), t.hue);
}

- (void)mouseDown:(NSEvent*)event { [self pick:event]; }
- (void)mouseDragged:(NSEvent*)event { [self pick:event]; }
@end

@implementation CSPMTColourTrack {
    Painted _colours, _greys;
    bool _known;
}

- (void)refresh {
    _known = false;
    self.needsDisplay = YES;
}

- (void)preparePictures {
    if (_known) return;
    const auto fill = [](Painted& picture, const std::function<Rgb(double)>& at) {
        picture.make(kSamples, 1, [&](uint8_t* rgba) {
            for (int i = 0; i < kSamples; ++i) {
                const Rgb c = at((i + 0.5) / kSamples);
                const double values[] = {c.r, c.g, c.b, 1};
                for (int k = 0; k < 4; ++k) rgba[i * 4 + k] = uint8_t(std::lround(values[k] * 255));
            }
        });
    };
    fill(_colours, colourAt);
    if (showsGrey) fill(_greys, [](double t) { return toRgb({t * 100, 0, 0}); });
    _known = true;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (void)drawRect:(NSRect)dirty {
    const CGFloat middle = std::round(self.bounds.size.height / 2);
    const NSRect frame = NSMakeRect(kKnob / 2, middle - kThick / 2, self.bounds.size.width - kKnob, kThick);
    [self preparePictures];
    NSBezierPath* box = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(frame, 0.5, 0.5) xRadius:kRadius - 1 yRadius:kRadius - 1];
    [NSGraphicsContext saveGraphicsState];
    [box addClip];
    _colours.draw(frame);
    if (showsGrey) _greys.draw(NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, kGrey));
    [NSGraphicsContext restoreGraphicsState];
    [edge(self) setStroke];
    [box stroke];
    if (position < 0) return;
    const CGFloat x = std::round(frame.origin.x + position * frame.size.width - kKnob / 2);
    NSBezierPath* knob = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x + 0.5, middle - kKnobHigh / 2 + 0.5, kKnob - 1, kKnobHigh - 1) xRadius:1.5 yRadius:1.5];
    [[NSColor colorWithWhite:0.93 alpha:1] setFill];
    [knob fill];
    [[NSColor colorWithWhite:0.15 alpha:1] setStroke];
    [knob stroke];
}

- (void)mouseDown:(NSEvent*)event { onPick(along(self, event, kKnob / 2)); }
- (void)mouseDragged:(NSEvent*)event { onPick(along(self, event, kKnob / 2)); }

- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilitySliderRole; }
- (id)accessibilityValue { return @(std::lround(std::max(position, 0.0) * 100)); }
- (BOOL)accessibilityPerformIncrement { return onPick(std::min(std::max(position, 0.0) + kStep, 1.0)), YES; }
- (BOOL)accessibilityPerformDecrement { return onPick(std::max(position - kStep, 0.0)), YES; }
@end
