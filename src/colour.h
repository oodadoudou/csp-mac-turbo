#pragma once
#include <cstdint>
#include <vector>

namespace turbo {
struct Rgb {
    double r, g, b;  // sRGB, 0..1
};

// CIE L* for lightness, so equal values turn into the same grey; Oklab for hue and chroma, which keeps blues blue.
struct Tone {
    double light;   // 0..100
    double chroma;  // Oklab
    double hue;     // radians
};

Tone toTone(Rgb colour);
Rgb toRgb(Tone tone);  // clipped to sRGB; use maxChroma first to keep lightness and hue
double maxChroma(double light, double hue);
Rgb mix(Rgb from, Rgb to, double t);  // even steps in Oklab

// All colours of one lightness on a square. Pale colours sit close together near grey, so distances from grey are
// spread out there. Positions are 0..1 from the lower left corner.
struct Spot {
    double x, y;
};
Spot spotOf(double chroma, double hue);
Tone toneAt(Spot spot, double light);  // chroma may lie outside sRGB

class Plane {
public:
    explicit Plane(int side);
    void draw(double light, uint8_t* rgba) const;  // row 0 is the top; colours outside sRGB are clipped

private:
    std::vector<float> a_, b_;
};
}  // namespace turbo
