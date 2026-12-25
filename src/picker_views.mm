#include "picker_views.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace turbo;
using namespace turbo::look;

namespace {

constexpr CGFloat kRing = 6, kKnob = 6, kGrey = 5;
constexpr int kSamples = 96, kHues = 540;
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

CGImageRef makeImage(const uint8_t* rgba, int width, int height) {
    static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFDataRef data = CFDataCreate(nullptr, rgba, CFIndex(width) * height * 4);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CGImageRef image = CGImageCreate(width, height, 8, 32, width * 4, space, CGBitmapInfo(kCGImageAlphaNoneSkipLast), provider, nullptr, true, kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CFRelease(data);
    return image;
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

void draw(const uint8_t* rgba, int width, int height, NSRect where) {
    CGImageRef image = makeImage(rgba, width, height);
    CGContextRef context = NSGraphicsContext.currentContext.CGContext;
    CGContextSetInterpolationQuality(context, kCGInterpolationMedium);
    CGContextDrawImage(context, where, image);
    CGImageRelease(image);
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
    std::vector<uint8_t> _pixels;
    int _side;
    double _drawn;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (NSPoint)pointOf:(Tone)t {
    const Spot s = spotOf(t.chroma, t.hue);
    return NSMakePoint(s.x * self.bounds.size.width, s.y * self.bounds.size.height);
}

- (NSBezierPath*)outline {
    NSBezierPath* path = [NSBezierPath bezierPath];
    for (int i = 0; i < kHues; ++i) {
        const double hue = i * 2 * M_PI / kHues;
        const NSPoint p = [self pointOf:{tone.light, maxChroma(tone.light, hue), hue}];
        i ? [path lineToPoint:p] : [path moveToPoint:p];
    }
    [path closePath];
    return path;
}

- (void)preparePicture {
    const int side = int(std::lround(self.bounds.size.width * self.window.backingScaleFactor));
    if (side != _side) {
        _side = side;
        _plane = std::make_unique<Plane>(side);
        _pixels.assign(size_t(side) * side * 4, 0);
        _drawn = -1;
    }
    if (_drawn == tone.light) return;
    _plane->draw(tone.light, _pixels.data());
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
    draw(_pixels.data(), _side, _side, frame);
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
    const Tone t = toneAt({p.x / self.bounds.size.width, p.y / self.bounds.size.height}, tone.light);
    onPick(std::min(t.chroma, maxChroma(t.light, t.hue)), t.hue);
}

- (void)mouseDown:(NSEvent*)event { [self pick:event]; }
- (void)mouseDragged:(NSEvent*)event { [self pick:event]; }
@end

@implementation CSPMTColourTrack

- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (void)drawRect:(NSRect)dirty {
    const NSRect frame = NSInsetRect(self.bounds, kKnob / 2, 3);
    uint8_t rgba[2][kSamples * 4];
    for (int i = 0; i < kSamples; ++i) {
        const double t = (i + 0.5) / kSamples;
        const Rgb c = colourAt(t), grey = showsGrey ? toRgb({t * 100, 0, 0}) : c;
        for (int row = 0; row < 2; ++row) {
            const Rgb& v = row ? grey : c;
            uint8_t* p = &rgba[row][i * 4];
            p[0] = uint8_t(std::lround(v.r * 255));
            p[1] = uint8_t(std::lround(v.g * 255));
            p[2] = uint8_t(std::lround(v.b * 255));
            p[3] = 255;
        }
    }
    NSBezierPath* box = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(frame, 0.5, 0.5) xRadius:kRadius - 1 yRadius:kRadius - 1];
    [NSGraphicsContext saveGraphicsState];
    [box addClip];
    draw(rgba[0], kSamples, 1, frame);
    if (showsGrey) draw(rgba[1], kSamples, 1, NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, kGrey));
    [NSGraphicsContext restoreGraphicsState];
    [edge(self) setStroke];
    [box stroke];
    if (position < 0) return;
    const CGFloat x = std::round(frame.origin.x + position * frame.size.width - kKnob / 2);
    NSBezierPath* knob = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x + 0.5, 0.5, kKnob - 1, self.bounds.size.height - 1) xRadius:1.5 yRadius:1.5];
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
