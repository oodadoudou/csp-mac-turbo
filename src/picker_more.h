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

// The wheel with sliders for hue, saturation and value, for red, green and blue, for both or for none. It covers the
// whole picker and lets through what lies between its parts.
@interface CSPMTWheelBoard : NSView {
@public
    std::function<void(turbo::Rgb)> onPick;
    std::function<void()> onCount;  // after the user chose other sliders
}
@property(nonatomic, readonly) int count;  // of the sliders chosen
- (void)show:(turbo::Rgb)colour;
- (void)rest;
- (void)fit:(const turbo::layout::Parts&)parts large:(bool)large;  // small is the wheel alone
@end

// Rows of colours to use again.
@interface CSPMTSwatches : NSView {
@public
    std::vector<turbo::Rgb> colours;
    int columns, rows;  // as many as there is room for
    std::function<void(turbo::Rgb)> onPick;
    std::function<void(size_t)> onRemove;  // offered on a right click when set
}
@end

namespace turbo::look {
constexpr size_t kMostSwatches = 120;
NSImage* wheelIcon();
NSImage* planeIcon();
}  // namespace turbo::look
