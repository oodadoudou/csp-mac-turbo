// Checks the colour picker's arithmetic. Usage: colour_test
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "../src/colour.h"
#include "../src/hsv.h"
#include "../src/picker_layout.h"
#include "../src/pigment.h"

using namespace turbo;
static int g_failures = 0;
static void check(bool ok, const char* what, double value) { printf("%s  %s (%.4g)\n", ok ? "PASS" : "FAIL", what, value); g_failures += !ok; }
static int byte(double v) { return int(std::lround(v * 255)); }
static int apart(Rgb a, Rgb b) { return std::max({std::abs(byte(a.r) - byte(b.r)), std::abs(byte(a.g) - byte(b.g)), std::abs(byte(a.b) - byte(b.b))}); }

static void checkLayout() {
    using namespace layout;
    double board = 1e9, over = 0, row = 1e9, square = 0, empty = 0, above = 0, across = 0;
    int covered = 0, beside = 0;
    for (bool large : {false, true})
        for (int count : {-1, 0, 3, 6})  // -1: the plane, which has its own four
            for (double w = leastWidth(large); w <= 1600; w += 13)
                for (double h = std::ceil(leastHeight(large, w, count >= 0, count < 0 ? kRows : count)); h <= 1100; h += 7) {
                    const Parts p = arrange({w, h}, large, count >= 0, count < 0 ? kRows : count);
                    const Box &b = p.board, &c = p.choice, &t = p.sliders, &s = p.swatches;
                    board = std::min({board, b.w, b.h});
                    row = std::min(row, p.row);
                    for (const Box& x : {b, c, t, s}) over = std::max({over, -x.x, -x.y, x.x + x.w - w, x.y + x.h - h});
                    const bool aside = b.x + b.w <= t.x, swatchesAside = !large && p.swatchRows && b.x + b.w <= s.x;
                    bool clear = aside || b.y >= t.y + t.h;
                    if (large && count >= 0) clear = clear && c.y >= t.y + t.h && (aside || b.y >= c.y + c.h);
                    if (p.swatchRows) {
                        clear = clear && (swatchesAside ? s.y >= t.y + t.h : t.y >= s.y + s.h);
                        square = std::max(square, std::fabs((s.w + kSwatchGap) / p.columns - (s.h - kSwatchHead + kSwatchGap) / p.swatchRows));
                    }
                    covered += !clear;
                    if (!large) {
                        above = std::max(above, b.h - b.w - (swatchesAside ? 1e9 : 0));
                        if (h >= 220) across = std::max(across, std::fabs(b.w - b.h));
                    }
                    if (aside) ++beside;
                    else if (large) empty = std::max(empty, (b.h - b.w) / ((w - 2 * kMargin + kSwatchGap) / p.columns));
                }
    check(board >= 100, "the board stays large enough to pick from, points", board);
    check(row >= kRow, "the sliders keep their height, points", row);
    check(over < 1e-6, "nothing leaves the window at any size, points over", over);
    check(!covered, "no part covers another, wrong sizes", covered);
    check(square < 1, "swatches are square, points off", square);
    check(empty < 1.05, "a high window leaves about a row of swatches empty at most, rows", empty);
    check(above <= 32, "a small window that is made higher fills up with swatches, points left empty", above);
    check(across <= 72, "a small window of any shape leaves no large empty patch, points", across);
    check(beside > 0, "a wide window puts the board beside the sliders, sizes", beside);
    const Parts usual = arrange(layout::usual(true), true, false, kRows), turned = arrange(layout::usual(true), true, true, 3), small = arrange(layout::usual(false), false, false, kRows);
    check(usual.columns == 10 && usual.swatchRows == 2 && usual.board.h > 243 && usual.board.y == turned.board.y && usual.swatches.h == turned.swatches.h && small.board.w == 150 && small.board.h == 150 && !small.swatchRows,
          "the usual picker is as before, and the same with either board", usual.board.h);
    const Size room{1300, 800}, none = fitted({0, 0}, true, room, false, kRows), tiny = fitted({1, 1}, true, room, true, 6), huge = fitted({9000, 9000}, true, room, false, kRows);
    check(none.w == 264 && none.h == 440 && tiny.w == leastWidth(true) && tiny.h == leastHeight(true, tiny.w, true, 6) && huge.w == 1300 && huge.h == 800, "a saved size is kept usable, height", tiny.h);
}

static void checkWheel() {
    int there = 0, wheel = 0, shown = 0;
    double hue = 0;
    constexpr int side = 376;
    std::vector<uint8_t> image(side * side * 4);
    for (int r = 0; r <= 255; r += 15)
        for (int g = 0; g <= 255; g += 15)
            for (int b = 0; b <= 255; b += 15) {
                const Rgb c{r / 255.0, g / 255.0, b / 255.0};
                const Hsv v = hsvOf(c, {0.3, 0.6, 0});
                there = std::max(there, apart(rgbOf(v), c));
                wheel = std::max(wheel, apart(rgbOf(triangleAt(spotOf(v), v.h)), c));
                hue = std::max(hue, std::fabs(std::remainder(ringHueAt(ringSpot(v.h)) - v.h, 1)));
            }
    check(there == 0, "HSV gives every colour back, worst difference", there);
    check(wheel == 0, "the triangle gives back the colour it marks, worst difference", wheel);
    check(hue < 1e-9, "the ring gives back the hue it marks, turns", hue);
    const Hsv black = hsvOf({0, 0, 0}, {0.3, 0.6, 1}), grey = hsvOf({0.5, 0.5, 0.5}, {0.3, 0.6, 1});
    check(black.h == 0.3 && black.s == 0.6 && grey.h == 0.3, "black and grey keep the hue chosen before", black.h);
    const Hsv far = triangleAt({5, 0.5}, 0.3);
    check(far.s > 0.999 && far.v > 0.999, "a drag past a corner stays on the corner", far.s);
    const auto start = std::chrono::steady_clock::now();
    drawTriangle(0.7, side, image.data());
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    for (int row = 0; row < side; row += 3)
        for (int column = 0; column < side; column += 3) {
            const Spot s{(column + 0.5) / side, 1 - (row + 0.5) / side};
            const Hsv v = triangleAt(s, 0.7);
            const Spot back = spotOf(v);
            if (std::hypot(back.x - s.x, back.y - s.y) > 1e-6) continue;  // outside the triangle
            const uint8_t* p = &image[(row * side + column) * 4];
            shown = std::max(shown, apart(rgbOf(v), {p[0] / 255.0, p[1] / 255.0, p[2] / 255.0}));
        }
    check(shown <= 1, "the triangle shows the colour that is picked, worst difference", shown);
    check(ms < 8, "one triangle is drawn well within a frame, ms", ms);
}

int main() {
    checkLayout();
    checkWheel();
    double back = 0, inside = 0, outside = -1;
    for (int r = 0; r <= 255; r += 15)
        for (int g = 0; g <= 255; g += 15)
            for (int b = 0; b <= 255; b += 15) {
                const Tone t = toTone({r / 255.0, g / 255.0, b / 255.0});
                const Rgb c = toRgb(t);
                back = std::max({back, std::fabs(c.r * 255 - r), std::fabs(c.g * 255 - g), std::fabs(c.b * 255 - b)});
                if (t.light > 0.5 && t.light < 99.5) inside = std::max(inside, t.chroma - maxChroma(t.light, t.hue));
                const Spot s = spotOf(t.chroma, t.hue);
                outside = std::max({outside, -s.x, s.x - 1, -s.y, s.y - 1});
            }
    check(back < 0.5, "every colour survives the round trip, worst error in 8-bit steps", back);
    check(inside < 0.002, "sRGB colours are inside the computed range", inside);
    check(outside < 0, "every sRGB colour is on the plane", outside);

    double drift = 0, turn = 0;
    for (double light = 5; light < 100; light += 5)
        for (int h = 0; h < 360; h += 5) {
            const double hue = h * M_PI / 180, chroma = maxChroma(light, hue);
            const Tone t = toTone(toRgb({light, chroma, hue}));
            drift = std::max(drift, std::fabs(t.light - light));
            turn = std::max(turn, std::fabs(std::remainder(t.hue - hue, 2 * M_PI)) * 180 / M_PI);
        }
    check(drift < 0.2, "strongest colours keep their lightness (one 8-bit grey step is 0.4)", drift);
    check(turn < 1, "strongest colours keep their hue, degrees", turn);

    const Tone red = toTone({1, 0, 0}), grey = toTone({0.4663, 0.4663, 0.4663});
    check(std::fabs(red.light - 53.24) < 0.05, "L* of pure red", red.light);
    check(std::fabs(grey.light - 50) < 0.05, "L* of mid grey", grey.light);
    const Rgb half = mix({0, 0, 0}, {1, 1, 1}, 0.5);
    check(std::fabs(half.r - half.b) < 1e-3, "black and white mix to a neutral grey", half.r - half.b);

    // expected values: spectral.js 3.0.0
    struct Paint {
        int from[3], to[3];
        double t;
        int result[3];
    };
    static const Paint kPaints[] = {
        {{26, 64, 191}, {250, 217, 26}, 0.5, {94, 158, 70}},     // blue and yellow give green
        {{204, 26, 26}, {26, 64, 191}, 0.25, {134, 40, 36}},
        {{232, 181, 154}, {74, 111, 176}, 0.8, {80, 118, 173}},
        {{0, 0, 0}, {255, 255, 255}, 0.5, {166, 166, 166}},
        {{0, 0, 0}, {0, 0, 0}, 0.5, {0, 0, 0}},
        {{26, 64, 191}, {250, 217, 26}, 0, {26, 64, 191}},
        {{26, 64, 191}, {250, 217, 26}, 1, {250, 217, 26}},
    };
    int off = 0;
    for (const Paint& p : kPaints) {
        const Rgb c = mixPaint({p.from[0] / 255.0, p.from[1] / 255.0, p.from[2] / 255.0}, {p.to[0] / 255.0, p.to[1] / 255.0, p.to[2] / 255.0}, p.t);
        off = std::max({off, std::abs(byte(c.r) - p.result[0]), std::abs(byte(c.g) - p.result[1]), std::abs(byte(c.b) - p.result[2])});
    }
    check(off <= 1, "paint mixes like spectral.js, worst difference", off);

    constexpr int side = 488;
    const Plane plane(side);
    std::vector<uint8_t> image(side * side * 4);
    int worst = 0;
    double best = 1e9;
    for (double light : {2.0, 20.0, 50.0, 80.0, 97.0}) {
        const auto start = std::chrono::steady_clock::now();
        plane.draw(light, image.data());
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        for (int row = 3; row < side; row += 7)
            for (int column = 3; column < side; column += 7) {
                const Tone t = toneAt({(column + 0.5) / side, 1 - (row + 0.5) / side}, light);
                if (t.chroma > maxChroma(light, t.hue)) continue;
                const Rgb c = toRgb(t);
                const uint8_t* p = &image[(row * side + column) * 4];
                worst = std::max({worst, std::abs(p[0] - byte(c.r)), std::abs(p[1] - byte(c.g)), std::abs(p[2] - byte(c.b))});
            }
    }
    check(worst <= 1, "the picture shows the colour that is picked, worst difference", worst);
    check(best < 16, "one picture is drawn within a frame, ms", best);
    return g_failures != 0;
}
