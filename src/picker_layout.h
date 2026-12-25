#pragma once
#include <algorithm>
#include <cmath>

// Where the parts of the picker go in a window of any size. Points from the lower left corner.
namespace turbo::layout {

struct Size {
    double w, h;
};
struct Box {
    double x, y, w, h;
};

inline constexpr double kMargin = 10, kRow = 26, kTrack = 20, kSwatchHead = 26, kSwatchGrid = 46;
inline constexpr int kRows = 4, kWheelRows = 6;
inline constexpr double kWheelGap = 9, kMostSwatches = 2;  // the swatches grow up to this many times

// Small keeps the board and the lightness only.
inline constexpr Size kDefault[] = {{170, 191}, {264, 440}}, kLeast[] = {{150, 150}, {220, 370}};
constexpr Size usual(bool large) { return kDefault[large]; }
constexpr Size least(bool large) { return kLeast[large]; }

// A saved size as it can be used: not below the least, not beyond the room there is.
inline Size fitted(Size wanted, bool large, Size room) {
    if (!(wanted.w > 0 && wanted.h > 0)) wanted = usual(large);
    return {std::round(std::max(std::min(wanted.w, room.w), least(large).w)), std::round(std::max(std::min(wanted.h, room.h), least(large).h))};
}

struct Parts {
    Box plane, wheel;  // either board; the wheel's box holds its sliders as well
    Box swatches;
    double rows;  // the lower edge of the last slider
};

inline Parts arrange(Size s, bool large) {
    const double width = s.w - 2 * kMargin, growth = std::clamp(std::min(s.w / usual(true).w, s.h / usual(true).h), 1.0, kMostSwatches);
    const double strip = large ? kSwatchHead + std::round(kSwatchGrid * growth) : 0, rows = large ? kMargin + strip : kMargin / 2;
    const double board = rows + (large ? kRows : 1) * kRow + kMargin / 2;
    const Box plane{kMargin, board, width, s.h - board - kMargin / 2};
    return {plane, large ? Box{kMargin, rows, width, s.h - rows - kMargin / 2} : plane, {kMargin, kMargin, width, strip}, rows};
}

// The largest square in the middle.
inline Box square(Box b) {
    const double side = std::floor(std::min(b.w, b.h));
    return {b.x + std::floor((b.w - side) / 2), b.y + std::floor((b.h - side) / 2), side, side};
}

inline Box wheelAbove(Size board) {
    const double sliders = kWheelRows * kRow + kWheelGap;
    return square({0, sliders, board.w, board.h - sliders});
}

}  // namespace turbo::layout
