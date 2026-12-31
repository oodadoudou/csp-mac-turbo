#pragma once
#include <algorithm>
#include <cmath>

// Where the parts of the picker go in a window of any size. Points from the lower left corner. The board lies above the
// sliders and the swatches, or beside them where that makes it larger. Room to spare becomes more swatches, never an
// empty patch.
namespace turbo::layout {

struct Size {
    double w, h;
};
struct Box {
    double x, y, w, h;
};
struct Parts {
    Box board, choice, sliders;  // the choice of the wheel's sliders has a line of its own
    double row;                  // the height of one slider
    Box swatches;                // with their heading
    int columns, swatchRows;
};

inline constexpr double kMargin = 10, kRow = 26, kSwatchHead = 26, kSwatchGap = 3;
inline constexpr int kRows = 4;  // sliders below the plane; the wheel has HSV, RGB, both or none

namespace detail {
inline constexpr double kTop = kMargin / 2, kNear = kMargin / 2, kMostRow = 30, kCell = 24.5, kMostGrowth = 1.3;
inline constexpr double kColumn = 220, kLeastBoard = 130;  // side by side
inline constexpr double kShare = 0.45, kSmallest = 100;    // of the width, for the board, before there are any swatches
inline constexpr double kFills = 0.9, kClearly = 1.15;     // larger, to be worth a change of places
inline constexpr int kUsualRows = 2, kLeastColumns = 5;

inline double choice(bool wheel) { return wheel ? kRow : 0; }
inline double block(bool wheel, int count) { return choice(wheel) + count * kRow; }
inline double row(int count, double spare) { return count > 0 && spare > 0 ? std::min(kRow + std::floor(2 * spare / count) / 2, kMostRow) : kRow; }
inline int columns(double width, double growth) { return std::max(kLeastColumns, int(std::lround((width + kSwatchGap) / (kCell * growth)))); }
inline double swatches(int rows, double cell) { return rows > 0 ? kSwatchHead + std::floor(rows * cell) - kSwatchGap : 0; }
inline int rowsIn(double height, double cell) { return std::max(0, int(std::floor((height - kSwatchHead + kSwatchGap) / cell))); }
}  // namespace detail

// Small has the board and the lightness only, until it is dragged larger than the board can use.
constexpr Size usual(bool large) { return large ? Size{264, 440} : Size{170, 191}; }
constexpr double leastWidth(bool large) { return large ? 220 : 150; }
inline double leastHeight(bool large, double w, bool wheel, int count) {
    using namespace detail;
    const double sliders = block(wheel, count);
    return !large ? 150 : kTop + kMargin + (w >= kMargin + kLeastBoard + kColumn ? std::max(sliders, kLeastBoard) : sliders + kSmallest + kNear);
}

// A saved size as it can be used: not below the least, not beyond the room there is.
inline Size fitted(Size wanted, bool large, Size room, bool wheel, int count) {
    if (!(wanted.w > 0 && wanted.h > 0)) wanted = usual(large);
    const double w = std::round(std::max(std::min(wanted.w, room.w), leastWidth(large)));
    return {w, std::round(std::max(std::min(wanted.h, room.h), leastHeight(large, w, wheel, count)))};
}

namespace detail {
inline Parts above(Size s, bool wheel, int count) {
    const double wide = s.w - 2 * kMargin, left = s.h - kTop - kMargin - kNear - block(wheel, count);
    const int columns = detail::columns(wide, std::clamp(std::min(s.w / usual(true).w, s.h / usual(true).h), 1.0, kMostGrowth));
    const double cell = (wide + kSwatchGap) / columns;
    const int first = std::min(rowsIn(left - std::max(kSmallest, kShare * wide), cell), kUsualRows), rows = std::max(first, rowsIn(left - wide, cell));
    const double strip = swatches(rows, cell), row = detail::row(count, left - strip - wide), sliders = kMargin + strip, chosen = sliders + count * row, board = chosen + choice(wheel) + kNear;
    return {{kMargin, board, wide, s.h - kTop - board}, {kMargin, chosen, wide, choice(wheel)}, {kMargin, sliders, wide, count * row}, row, {kMargin, kMargin, wide, strip}, columns, rows};
}

inline Parts beside(Size s, double high, double side, bool wheel, int count) {
    const double x = 2 * kMargin + side, wide = s.w - x - kMargin, left = high - block(wheel, count);
    const int columns = detail::columns(wide, std::clamp(high / (block(false, kRows) + swatches(kUsualRows, kCell)), 1.0, kMostGrowth));
    const double cell = (wide + kSwatchGap) / columns;
    const int rows = rowsIn(left, cell);
    const double strip = swatches(rows, cell), row = detail::row(count, left - strip), chosen = s.h - kTop - choice(wheel), sliders = chosen - count * row;
    return {{kMargin, kMargin, side, high}, {x, chosen, wide, choice(wheel)}, {x, sliders, wide, count * row}, row, {x, sliders - strip, wide, strip}, columns, rows};
}

// The board as large as it goes, with swatches in the room it cannot use: below it in a high window, beside it in a wide
// one. The board gives up a little where that saves an empty patch.
inline Parts compact(Size s) {
    const double wide = s.w - 2 * kMargin, high = s.h - kTop - kRow - 2 * kNear, base = 2 * kNear + kRow;
    const Parts bare = {{kMargin, base, wide, high}, {}, {kMargin, kNear, wide, kRow}, kRow, {}, 0, 0};
    const auto growth = [](double size, double usual) { return std::clamp(size / usual, 1.0, kMostGrowth); };
    if (high >= wide) {
        const int columns = detail::columns(wide, growth(s.w, usual(true).w));
        const double cell = (wide + kSwatchGap) / columns, spare = high - wide;
        const int nearest = int(std::lround((spare - kNear - kSwatchHead + kSwatchGap) / cell)), rows = std::max(nearest, spare > (kNear + swatches(1, cell)) / 2 ? 1 : 0);
        if (!rows) return bare;
        const double strip = swatches(rows, cell), slider = kMargin + strip, board = slider + kRow + kNear;
        return {{kMargin, board, wide, s.h - kTop - board}, {}, {kMargin, slider, wide, kRow}, kRow, {kMargin, kMargin, wide, strip}, columns, rows};
    }
    const double spare = wide - high, cell = std::clamp((spare - kMargin + kSwatchGap) / kLeastColumns, kCell, kCell * growth(high, usual(true).w - 2 * kMargin));
    const int columns = std::max(kLeastColumns, int(std::lround((spare - kMargin + kSwatchGap) / cell))), rows = rowsIn(high, cell);
    const double across = columns * cell - kSwatchGap, board = wide - kMargin - across, strip = swatches(rows, cell);
    if (!rows || board < kSmallest || spare < (kMargin + across) / 2) return bare;
    return {{kMargin, base, board, high}, {}, {kMargin, kNear, wide, kRow}, kRow, {2 * kMargin + board, base + high - strip, across, strip}, columns, rows};
}
}  // namespace detail

inline Parts arrange(Size s, bool large, bool wheel, int count) {
    using namespace detail;
    if (!large) return compact(s);
    const Parts stacked = above(s, wheel, count);
    const double high = s.h - kTop - kMargin, side = std::min(high, s.w - kMargin - kColumn), other = std::min(stacked.board.w, stacked.board.h) * (stacked.swatchRows ? kClearly : 1);
    const bool fits = side >= kLeastBoard && high >= block(wheel, count), better = (side >= kFills * high && side >= other) || stacked.board.h < kSmallest;
    return fits && better ? beside(s, high, side, wheel, count) : stacked;
}

// The largest square in the middle.
inline Box square(Box b) {
    const double side = std::floor(std::min(b.w, b.h));
    return {b.x + std::floor((b.w - side) / 2), b.y + std::floor((b.h - side) / 2), side, side};
}

}  // namespace turbo::layout
