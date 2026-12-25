#pragma once
#include <vector>

#include "hsv.h"
#include "picker_views.h"

// A ring of hues around a triangle of tints and shades.
@interface CSPMTColourWheel : NSView {
@public
    turbo::Hsv colour;
    std::function<void(turbo::Hsv)> onPick;
}
- (void)rest;
@end

// The wheel with sliders for hue, saturation and value, and for red, green and blue.
@interface CSPMTWheelBoard : NSView {
@public
    std::function<void(turbo::Rgb)> onPick;
}
- (void)show:(turbo::Rgb)colour;
- (void)rest;
- (void)fit:(NSRect)frame large:(bool)large;  // small is the wheel alone
@end

// Rows of colours to use again.
@interface CSPMTSwatches : NSView {
@public
    std::vector<turbo::Rgb> colours;
    std::function<void(turbo::Rgb)> onPick;
    std::function<void(size_t)> onRemove;  // offered on a right click when set
}
@end

namespace turbo::look {
constexpr int kSwatchColumns = 10, kSwatchRows = 2;
constexpr size_t kSwatches = kSwatchColumns * kSwatchRows;
NSImage* wheelIcon();
NSImage* planeIcon();
}  // namespace turbo::look
