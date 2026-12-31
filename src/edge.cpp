#include "edge.h"

#include <arm_neon.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

#pragma STDC FP_CONTRACT OFF  // results have to match CSP bit for bit

namespace turbo {

EdgeDistanceFn g_cspEdgeDistance = nullptr;

namespace {

using csp::at;
constexpr uint16_t kFar = 0xffff;
constexpr int kMaxRadius = 180;  // squared distances up to 2 r^2 have to fit in 16 bits
constexpr double kHalf = 0.50000001;

struct Edge {
    void* raw;
    void* mask() const { return at<void*>(raw, 0x8); }
    void* prepared() const { return at<void*>(raw, 0x10); }  // CSP can also take the edge from a ready-made surface
    double radius() const { return at<double>(raw, 0x20); }
    int reach() const { return at<int>(raw, 0x28); }
    double slope() const { return at<double>(raw, 0x30); }
    double peak() const { return at<double>(raw, 0x38); }
    int darken() const { return at<int>(raw, 0x40); }
    csp::Rect bounds() const { return at<csp::Rect>(raw, 0x44); }
    // CSP clears this row number after each compositing job, so it can tell which job a result belongs to.
    // 4.1 remembers no rows but the columns around the last pixel; there it is the number of columns.
    uint32_t& job() const { return at<uint32_t>(raw, layout::edgeColumns ? layout::edgeColumns : 0xf0); }
    // Makes 4.1 start afresh instead of believing that number.
    void forgetLastPixel() const {
        if (layout::edgeColumns) at<int>(raw, 0xe8) = std::numeric_limits<int>::min();
    }

    // At a distance of exactly the radius the edge has no strength left, so not finding such a pixel changes nothing.
    bool supported() const {
        return !prepared() && mask() && reach() >= 1 && reach() <= kMaxRadius && radius() <= reach() + 1.0;
    }
    // Close to the lower end CSP's search depends on which pixels were asked for earlier; those rows stay with CSP.
    int end() const { return bounds().bottom - reach() - 2; }
};

// Squared distance to the nearest unpainted pixel and the strongest coverage, both within `reach`, for one tile.
struct Field {
    uint32_t job = 0;
    csp::Rect area{};
    std::vector<uint16_t> nearest, strongest;

    int width() const { return area.right - area.left; }
    size_t index(int x, int y) const { return size_t(y - area.top) * size_t(width()) + size_t(x - area.left); }
    bool covers(const Edge& e, const csp::Rect& want) const {
        return job && job == e.job() && want.left >= area.left && want.right <= area.right && want.top >= area.top &&
               want.bottom <= area.bottom;
    }
};
thread_local Field t_field;

struct Plane {
    int width, height;
    std::vector<uint16_t> data;
    void reset(int w, int h, uint16_t value) {
        width = w;
        height = h;
        data.assign(size_t(w) * size_t(h) + 16, value);
    }
    uint16_t* row(int y) { return data.data() + size_t(y) * size_t(width); }
};
thread_local Plane t_mask, t_far;

template <class Op>
inline void zip(uint16_t* out, const uint16_t* a, const uint16_t* b, int n, Op op) {
    int i = 0;
    for (; i + 8 <= n; i += 8) vst1q_u16(out + i, op(vld1q_u16(a + i), vld1q_u16(b + i)));
    for (; i < n; ++i) vst1q_lane_u16(out + i, op(vld1q_dup_u16(a + i), vld1q_dup_u16(b + i)), 0);
}

inline uint16x8_t larger(uint16x8_t a, uint16x8_t b) { return vmaxq_u16(a, b); }

// Calls merge(offset) so that afterwards every element holds the maximum of `window` successive ones.
template <class Merge>
void slidingMax(int window, Merge merge) {
    int span = 1;
    for (; span * 2 <= window; span *= 2) merge(span);
    if (span < window) merge(window - span);
}

bool readMask(const Edge& e, const csp::Rect& around, Plane& out) {
    // Whatever lies outside the locked part is out of reach of every pixel CSP asks about, so it can stay zero.
    const csp::Rect in = around.within(e.bounds()).within(csp::locked(e.mask()));
    for (int y = in.top; y < in.bottom;) {
        int nextY = in.bottom;
        for (int x = in.left; x < in.right;) {
            const csp::Tile t = csp::seek(e.mask(), x, y);
            if (!t.rect.contains(x, y) || t.step != 2) return false;
            const int right = std::min(t.rect.right, in.right), bottom = std::min(t.rect.bottom, in.bottom);
            for (int row = y; t.pixels && row < bottom; ++row)
                std::copy_n(reinterpret_cast<const uint16_t*>(t.pixels + long(row - t.rect.top) * t.pitch) + (x - t.rect.left),
                            right - x, out.row(row - around.top) + (x - around.left));
            nextY = std::min(nextY, bottom);
            x = right;
        }
        y = nextY;
    }
    return true;
}

// Per column: rows to the nearest unpainted pixel above or below, squared.
void columnDistances(const Edge& e, const csp::Rect& around, Plane& mask, Plane& far) {
    const int r = e.reach(), w = mask.width, rows = mask.height - 2 * r;
    const csp::Rect b = e.bounds();
    const int left = std::clamp(b.left - around.left, 0, w), right = std::clamp(b.right - around.left, left, w);
    const int top = std::clamp(b.top - around.top, 0, mask.height);
    far.reset(w, rows, kFar);
    std::vector<uint16_t> running(size_t(w) + 8, kFar);
    const uint16x8_t one = vdupq_n_u16(1);
    const auto advance = [&](int y) {
        if (y < top)  // above the bounds nothing counts as unpainted
            return zip(running.data(), running.data(), running.data(), w, [&](uint16x8_t d, uint16x8_t) { return vqaddq_u16(d, one); });
        zip(running.data() + left, running.data() + left, mask.row(y) + left, right - left,
            [&](uint16x8_t d, uint16x8_t m) { return vandq_u16(vqaddq_u16(d, one), vtstq_u16(m, m)); });
    };
    for (int y = top; y < rows + r; ++y) {
        advance(y);
        if (y >= r) std::copy(running.begin(), running.begin() + w, far.row(y - r));
    }
    std::fill(running.begin(), running.end(), kFar);
    const uint16x8_t limit = vdupq_n_u16(uint16_t(r));
    for (int y = mask.height - 1; y >= r; --y) {
        advance(y);
        if (y < rows + r)
            zip(far.row(y - r), far.row(y - r), running.data(), w, [&](uint16x8_t above, uint16x8_t below) {
                const uint16x8_t d = vminq_u16(above, below);
                return vorrq_u16(vmulq_u16(d, d), vcgtq_u16(d, limit));
            });
    }
}

bool solve(const Edge& e, const csp::Rect& area, Field& f) {
    const int r = e.reach(), w = area.right - area.left, h = area.bottom - area.top;
    const csp::Rect around = {area.left - r, area.top - r, area.right + r, area.bottom + r};
    f.job = 0;
    t_mask.reset(w + 2 * r, h + 2 * r, 0);
    if (!readMask(e, around, t_mask)) return false;
    columnDistances(e, around, t_mask, t_far);
    f.area = area;
    f.nearest.assign(size_t(w) * size_t(h), kFar);
    f.strongest.resize(size_t(w) * size_t(h));

    const int window = 2 * r + 1;
    slidingMax(window, [&](int offset) {
        for (int y = 0; y + offset < t_mask.height; ++y) zip(t_mask.row(y), t_mask.row(y), t_mask.row(y + offset), t_mask.width, larger);
    });
    for (int y = 0; y < h; ++y) {
        uint16_t* line = t_mask.row(y);
        slidingMax(window, [&](int offset) { zip(line, line, line + offset, t_mask.width - offset, larger); });
        std::copy_n(line, w, f.strongest.data() + size_t(y) * size_t(w));

        const uint16_t* far = t_far.row(y);
        if (std::all_of(far, far + t_far.width, [](uint16_t v) { return v == kFar; })) continue;
        uint16_t* best = f.nearest.data() + size_t(y) * size_t(w);
        for (int i = 0; i <= r; ++i) {
            const uint16x8_t d = vdupq_n_u16(uint16_t(i * i));
            const auto nearer = [&](uint16x8_t old, uint16x8_t column) { return vminq_u16(old, vqaddq_u16(column, d)); };
            zip(best, best, far + r - i, w, nearer);
            if (i) zip(best, best, far + r + i, w, nearer);
        }
    }
    static std::atomic<uint32_t> jobs{0};
    e.forgetLastPixel();
    f.job = e.job() = ++jobs | 0x80000000u;  // negative, so CSP never takes it for one of its rows
    return true;
}

// A tile that cannot be solved is left to CSP for a while instead of being tried again for every pixel.
bool prepare(const Edge& e, csp::Rect want) {
    thread_local int pause = 0;
    want.bottom = std::min(want.bottom, e.end());
    if (t_field.covers(e, want)) return true;
    if (pause > 0) return --pause, false;
    if (solve(e, want, t_field)) return true;
    pause = 4096;
    return false;
}

// Strength of the edge by squared distance.
struct Profile {
    double radius = -1, slope = 0, peak = 0;
    std::vector<double> weight;
    int size() const { return int(weight.size()); }

    void update(const Edge& e) {
        if (radius == e.radius() && slope == e.slope() && peak == e.peak()) return;
        radius = e.radius();
        slope = e.slope();
        peak = e.peak();
        weight.clear();
        for (int d2 = 0; double(d2) <= radius * radius; ++d2) {
            const double d = std::sqrt(double(d2));
            weight.push_back(d > 1.0 ? (radius - d) * slope : peak);
        }
    }
};
thread_local Profile t_profile;

inline double dither(int x, int y) {
    static const uint8_t* noise = csp::function<const uint8_t*>(address::edgeNoise);
    return std::fma(double(noise[(x & 15) | (y & 15) << 4]), 0.0004, 0.95);
}

inline void darken(uint32_t* const colour[3], double strength, double share) {
    const uint32_t top = std::max({*colour[0], *colour[1], *colour[2]});
    const double left = std::fma(-strength, share, double(top));
    const double scale = left > 0 ? left / double(top) : 0;
    for (int k = 0; k < 3; ++k) *colour[k] = left > 0 ? uint32_t(scale * double(*colour[k]) + kHalf) : 0;
}

}  // namespace

int edgeDistance(void* raw, int x, int y, double* distance, uint16_t* strongest) {
    const Edge e{raw};
    constexpr int kCell = 256;  // CSP asks row by row through a whole tile
    const int left = x & -kCell, top = y & -kCell;
    if (!e.supported() || y >= e.end() || !prepare(e, {left, top, left + kCell, top + kCell}))
        return g_cspEdgeDistance(raw, x, y, distance, strongest);
    const size_t i = t_field.index(x, y);
    *strongest = t_field.strongest[i];
    const uint32_t d2 = t_field.nearest[i];
    if (d2 == 0 || d2 == kFar || e.radius() * e.radius() < double(d2)) return 0;
    *distance = std::sqrt(double(d2));
    return 1;
}

std::optional<int> edgeOrderedFrom(void* raw) {
    const Edge e{raw};
    if (!e.supported()) return std::nullopt;
    return std::max(e.end(), 0);
}

EdgeTile solveEdge(void* raw, const csp::Rect& tile) {
    const Edge e{raw};
    EdgeTile out{raw, tile, tile.top, nullptr, nullptr, 0, nullptr, 0};
    if (!e.supported() || tile.top >= e.end() || !prepare(e, tile)) return out;
    t_profile.update(e);
    const size_t first = t_field.index(tile.left, tile.top);
    out.end = std::min(tile.bottom, e.end());
    out.nearest = t_field.nearest.data() + first;
    out.strongest = t_field.strongest.data() + first;
    out.stride = t_field.width();
    out.weight = t_profile.weight.data();
    out.reach = uint32_t(t_profile.size());
    return out;
}

void edgeRow(const EdgeTile& tile, int y, const PaintRow& row) {
    const int left = tile.area.left, width = tile.area.right - left;
    if (y >= tile.end) {
        using Apply = void (*)(void*, int, int, uint32_t*, uint32_t*, uint32_t*, uint32_t*, int);
        const auto apply = csp::function<Apply>(address::edgeApply);
        for (int i = 0; i < width; ++i)
            if (row.touched[i]) apply(tile.edge, left + i, y, row.red + i, row.green + i, row.blue + i, row.m + i, 1);
        return;
    }
    const uint16_t* near = tile.nearest + (y - tile.area.top) * tile.stride;
    const uint16_t* strong = tile.strongest + (y - tile.area.top) * tile.stride;
    const double darkness = Edge{tile.edge}.darken();
    for (int i = 0; i < width; ++i) {
        if (near[i] - 1u >= tile.reach - 1u || !row.touched[i]) continue;
        const double added = dither(left + i, y) * (tile.weight[near[i]] * double(strong[i]));
        const double sum = added + double(row.m[i]);
        row.m[i] = sum < 32768.0 ? uint32_t(sum + kHalf) : 0x8000u;
        if (darkness == 0) continue;
        uint32_t* const colour[3] = {row.red + i, row.green + i, row.blue + i};
        darken(colour, darkness, added / sum);
    }
}

}  // namespace turbo
