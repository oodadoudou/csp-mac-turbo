#include "colour.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace turbo {
namespace {

// https://bottosson.github.io/posts/oklab/ : cone responses are cubes of lightness plus these shares of a and b.
constexpr double kA[3] = {0.3963377774, -0.1055613458, -0.0894841775};
constexpr double kB[3] = {0.2158037573, -0.0638541728, -1.2914855480};
constexpr double kToLinear[3][3] = {{4.0767416621, -3.3077115913, 0.2309699292},
                                    {-1.2684380046, 2.6097574011, -0.3413193965},
                                    {-0.0041960863, -0.7034186147, 1.7076147010}};
constexpr double kToCone[3][3] = {{0.4122214708, 0.5363325363, 0.0514459929},
                                  {0.2119034982, 0.6806995451, 0.1073969566},
                                  {0.0883024619, 0.2817188376, 0.6299787005}};
constexpr double kLuma[3] = {0.2126, 0.7152, 0.0722};

constexpr double luminanceOfCone(int k) { return kLuma[0] * kToLinear[0][k] + kLuma[1] * kToLinear[1][k] + kLuma[2] * kToLinear[2][k]; }
constexpr double kLumaCone[3] = {luminanceOfCone(0), luminanceOfCone(1), luminanceOfCone(2)};

constexpr double kSpread = 0.6, kFullChroma = 0.33;
constexpr double kSpan = 1.86, kCentreX = 0.045, kCentreY = -0.115;  // square around every sRGB colour
constexpr int kSteps = 16384;

double decode(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double encode(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }

double luminance(double light) { return light > 8 ? std::pow((light + 16) / 116, 3) : light * 27 / 24389; }
double lightness(double y) { return y > 216.0 / 24389 ? 116 * std::cbrt(y) - 16 : y * 24389 / 27; }

struct Lab {
    double l, a, b;
};

Lab toLab(Rgb c) {
    const double v[3] = {decode(c.r), decode(c.g), decode(c.b)};
    double q[3];
    for (int i = 0; i < 3; ++i) q[i] = std::cbrt(kToCone[i][0] * v[0] + kToCone[i][1] * v[1] + kToCone[i][2] * v[2]);
    return {0.2104542553 * q[0] + 0.7936177850 * q[1] - 0.0040720468 * q[2], 1.9779984951 * q[0] - 2.4285922050 * q[1] + 0.4505937099 * q[2],
            0.0259040371 * q[0] + 0.7827717662 * q[1] - 0.8086757660 * q[2]};
}

std::array<double, 3> toLinear(Lab c) {
    double q[3];
    for (int i = 0; i < 3; ++i) {
        const double s = c.l + kA[i] * c.a + kB[i] * c.b;
        q[i] = s * s * s;
    }
    std::array<double, 3> v;
    for (int i = 0; i < 3; ++i) v[i] = kToLinear[i][0] * q[0] + kToLinear[i][1] * q[1] + kToLinear[i][2] * q[2];
    return v;
}

Rgb clipped(const std::array<double, 3>& v) {
    const auto one = [](double x) { return encode(std::clamp(x, 0.0, 1.0)); };
    return {one(v[0]), one(v[1]), one(v[2])};
}

// Oklab lightness that gives luminance y for this a and b.
template <class F>
F solveLight(F y, F start, F a, F b, int rounds) {
    F s[3];
    for (int i = 0; i < 3; ++i) s[i] = F(kA[i]) * a + F(kB[i]) * b;
    F l = start;
    for (int n = 0; n < rounds; ++n) {
        F value = -y, slope = F(1e-6);
        for (int i = 0; i < 3; ++i) {
            const F q = l + s[i], part = F(kLumaCone[i]) * q * q;
            value += part * q;
            slope += 3 * part;
        }
        l -= value / slope;
    }
    return l;
}

std::array<double, 3> linearOf(Tone t) {
    const double y = luminance(t.light), a = t.chroma * std::cos(t.hue), b = t.chroma * std::sin(t.hue);
    return toLinear({solveLight(y, std::cbrt(y), a, b, 8), a, b});
}

// On the way to pure blue Oklab leaves sRGB by up to 0.9 % of the luminance and comes back; clipping that is invisible.
bool fits(Tone t) {
    const double least = -0.0095 * luminance(t.light);
    for (double v : linearOf(t))
        if (v < least || v > 1 + 1e-6) return false;
    return true;
}

const std::array<uint8_t, kSteps + 1>& encoded() {
    static const auto table = [] {
        std::array<uint8_t, kSteps + 1> t;
        for (int i = 0; i <= kSteps; ++i) t[i] = uint8_t(std::lround(encode(double(i) / kSteps) * 255));
        return t;
    }();
    return table;
}

}  // namespace

Tone toTone(Rgb c) {
    const Lab lab = toLab(c);
    const double y = kLuma[0] * decode(c.r) + kLuma[1] * decode(c.g) + kLuma[2] * decode(c.b);
    return {std::clamp(lightness(y), 0.0, 100.0), std::hypot(lab.a, lab.b), std::atan2(lab.b, lab.a)};
}

Rgb toRgb(Tone t) { return clipped(linearOf(t)); }

double maxChroma(double light, double hue) {
    if (light <= 0 || light >= 100) return 0;
    double low = 0, high = kFullChroma;
    for (int i = 0; i < 24; ++i) {
        const double middle = (low + high) / 2;
        (fits({light, middle, hue}) ? low : high) = middle;
    }
    return low;
}

Rgb mix(Rgb from, Rgb to, double t) {
    const Lab p = toLab(from), q = toLab(to);
    return clipped(toLinear({p.l + (q.l - p.l) * t, p.a + (q.a - p.a) * t, p.b + (q.b - p.b) * t}));
}

Spot spotOf(double chroma, double hue) {
    const double far = std::pow(chroma / kFullChroma, kSpread);
    return {(far * std::cos(hue) - kCentreX) / kSpan + 0.5, (far * std::sin(hue) - kCentreY) / kSpan + 0.5};
}

Tone toneAt(Spot s, double light) {
    const double x = (s.x - 0.5) * kSpan + kCentreX, y = (s.y - 0.5) * kSpan + kCentreY;
    return {light, kFullChroma * std::pow(std::hypot(x, y), 1 / kSpread), std::atan2(y, x)};
}

Plane::Plane(int side) : a_(size_t(side) * side), b_(a_.size()) {
    for (int row = 0, i = 0; row < side; ++row)
        for (int column = 0; column < side; ++column, ++i) {
            const Tone t = toneAt({(column + 0.5) / side, 1 - (row + 0.5) / side}, 0);
            a_[i] = float(t.chroma * std::cos(t.hue));
            b_[i] = float(t.chroma * std::sin(t.hue));
        }
}

void Plane::draw(double light, uint8_t* rgba) const {
    const auto& table = encoded();
    const float y = float(luminance(light)), start = std::cbrt(y);
    for (size_t i = 0; i < a_.size(); ++i) {
        const float a = a_[i], b = b_[i], l = solveLight(y, start, a, b, 4);
        float q[3];
        for (int k = 0; k < 3; ++k) {
            const float s = l + float(kA[k]) * a + float(kB[k]) * b;
            q[k] = s * s * s;
        }
        for (int k = 0; k < 3; ++k) {
            const float v = float(kToLinear[k][0]) * q[0] + float(kToLinear[k][1]) * q[1] + float(kToLinear[k][2]) * q[2];
            rgba[i * 4 + k] = table[int(std::clamp(v, 0.0f, 1.0f) * kSteps + 0.5f)];
        }
        rgba[i * 4 + 3] = 255;
    }
}

}  // namespace turbo
