#include "hsv.h"

#include <algorithm>
#include <cmath>

namespace turbo {
namespace {

constexpr double kReach = 0.385;  // from the centre to a corner of the triangle
const double kHalfHeight = kReach * std::sqrt(3) / 2;

struct Shares {
    double full, white, black;  // add up to 1
};

Shares sharesAt(Spot p) {
    const Corners c = triangle();
    const double full = (p.x - c.white.x) / (c.full.x - c.white.x);
    const double centre = (c.white.y + c.black.y) / 2;
    const double white = (1 - full) / 2 + (p.y - centre) / (c.white.y - c.black.y);
    return {full, white, 1 - full - white};
}

Spot nearestOnLine(Spot p, Spot a, Spot b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    return {a.x + t * dx, a.y + t * dy};
}

double squareDistance(Spot a, Spot b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

Spot nearestInside(Spot p) {
    const Shares s = sharesAt(p);
    if (s.full >= 0 && s.white >= 0 && s.black >= 0) return p;
    const Corners c = triangle();
    const Spot edges[] = {nearestOnLine(p, c.full, c.white), nearestOnLine(p, c.white, c.black), nearestOnLine(p, c.black, c.full)};
    return *std::min_element(std::begin(edges), std::end(edges), [&](Spot a, Spot b) { return squareDistance(a, p) < squareDistance(b, p); });
}

void put(uint8_t* p, Rgb c) {
    p[0] = uint8_t(std::lround(c.r * 255));
    p[1] = uint8_t(std::lround(c.g * 255));
    p[2] = uint8_t(std::lround(c.b * 255));
    p[3] = 255;
}

Spot centreOf(int row, int column, int side) { return {(column + 0.5) / side, 1 - (row + 0.5) / side}; }

}  // namespace

Rgb rgbOf(Hsv c) {
    const auto channel = [&](double n) {
        const double k = std::fmod(n + (c.h - std::floor(c.h)) * 6, 6);
        return c.v * (1 - c.s * std::clamp(std::min(k, 4 - k), 0.0, 1.0));
    };
    return {channel(5), channel(3), channel(1)};
}

Hsv hsvOf(Rgb c, Hsv before) {
    const double most = std::max({c.r, c.g, c.b}), span = most - std::min({c.r, c.g, c.b});
    if (most <= 0) return {before.h, before.s, 0};
    if (span <= 0) return {before.h, 0, most};
    const double sixth = most == c.r ? (c.g - c.b) / span : most == c.g ? 2 + (c.b - c.r) / span : 4 + (c.r - c.g) / span;
    return {sixth / 6 - std::floor(sixth / 6), span / most, most};
}

Corners triangle() {
    const double left = 0.5 - kReach / 2;
    return {{0.5 + kReach, 0.5}, {left, 0.5 + kHalfHeight}, {left, 0.5 - kHalfHeight}};
}

Spot spotOf(Hsv c) {
    const Corners k = triangle();
    const double full = c.v * c.s, white = c.v * (1 - c.s), black = 1 - c.v;
    return {full * k.full.x + white * k.white.x + black * k.black.x, full * k.full.y + white * k.white.y + black * k.black.y};
}

Hsv triangleAt(Spot spot, double h) {
    const Shares s = sharesAt(nearestInside(spot));
    const double full = std::clamp(s.full, 0.0, 1.0), white = std::clamp(s.white, 0.0, 1.0), v = std::min(full + white, 1.0);
    return {h, v > 0 ? std::min(full / v, 1.0) : 0, v};
}

Spot ringSpot(double h) {
    const double radius = (kRingInside + kRingOutside) / 2;
    return {0.5 + radius * std::sin(h * 2 * M_PI), 0.5 + radius * std::cos(h * 2 * M_PI)};
}

double ringHueAt(Spot p) {
    const double h = std::atan2(p.x - 0.5, p.y - 0.5) / (2 * M_PI);
    return h - std::floor(h);
}

bool onRing(Spot p) { return std::hypot(p.x - 0.5, p.y - 0.5) >= kRingInside; }

void drawRing(int side, uint8_t* rgba) {
    for (int row = 0; row < side; ++row)
        for (int column = 0; column < side; ++column) put(rgba + (size_t(row) * side + column) * 4, rgbOf(Hsv{ringHueAt(centreOf(row, column, side)), 1, 1}));
}

// White and the full colour are added up by their shares, which is what saturation and value amount to.
void drawTriangle(double h, int side, uint8_t* rgba) {
    const Rgb full = rgbOf(Hsv{h, 1, 1});
    for (int row = 0; row < side; ++row)
        for (int column = 0; column < side; ++column) {
            const Shares s = sharesAt(centreOf(row, column, side));
            const double f = std::clamp(s.full, 0.0, 1.0), w = std::clamp(s.white, 0.0, 1.0);
            const auto channel = [&](double v) { return std::min(w + f * v, 1.0); };
            put(rgba + (size_t(row) * side + column) * 4, {channel(full.r), channel(full.g), channel(full.b)});
        }
}
}  // namespace turbo
