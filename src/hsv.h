#pragma once
#include "colour.h"

namespace turbo {
// The colours of CSP's own wheel: hue in turns, saturation and value 0..1.
struct Hsv {
    double h, s, v;
};
Rgb rgbOf(Hsv colour);
Hsv hsvOf(Rgb colour, Hsv before);  // keeps the hue of a grey and the saturation of black, which have none of their own

// A ring of hues, red on top and clockwise, around a triangle with white, black and the full colour in its corners.
// Positions are 0..1 from the lower left corner.
inline constexpr double kRingInside = 0.41, kRingOutside = 0.5;
struct Corners {
    Spot full, white, black;
};
Corners triangle();
Spot spotOf(Hsv colour);              // in the triangle
Hsv triangleAt(Spot spot, double h);  // the nearest colour if the spot lies outside
Spot ringSpot(double h);
double ringHueAt(Spot spot);
bool onRing(Spot spot);
void drawRing(int side, uint8_t* rgba);  // row 0 is the top
void drawTriangle(double h, int side, uint8_t* rgba);
}  // namespace turbo
