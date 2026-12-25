#pragma once
#import <AppKit/AppKit.h>

#include <functional>

#include "colour.h"

// The colours of one lightness. Grey is at the dot, stronger colours lie further out.
@interface CSPMTColourPlane : NSView {
@public
    turbo::Tone tone;  // drawn at the ring; its lightness decides the picture
    std::function<void(double chroma, double hue)> onPick;
}
@end

// A slider whose track shows the colour each position gives.
@interface CSPMTColourTrack : NSView {
@public
    double position;  // 0..1, negative when nothing is chosen
    bool showsGrey;   // adds the grey of the same lightness below
    std::function<turbo::Rgb(double)> colourAt;
    std::function<void(double)> onPick;
}
@end

// A picture in the title bar that lies on steel blue while it is lit, like the panel's switches.
@interface CSPMTIconButton : NSButton
@property(nonatomic) bool lit;
@end

namespace turbo::look {
NSColor* panel(NSView* view);
NSColor* text(NSView* view);
NSColor* well(NSView* view);
NSColor* edge(NSView* view);
NSColor* colour(Rgb c);
NSTextField* label(NSView* parent, bool number);
void put(NSTextField* field, NSRect row);  // in the middle of its row
void draw(const uint8_t* rgba, int width, int height, NSRect where);
void mark(NSPoint centre, Rgb inside);  // rings the colour in use
constexpr CGFloat kRadius = 3;
}  // namespace turbo::look
