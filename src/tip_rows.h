#pragma once
// Reads one row of a brush tip, eight pixels at a time. Shared by the plain tips (tips.cpp) and the colour-mixing ones (mix.cpp).
#include <arm_neon.h>
#include <cstdint>
#include <cstring>

#include "csp_layout.h"

namespace turbo::rows {

using csp::at;
constexpr int kStep = 8;

struct Wide {
    uint32x4_t lo, hi;
};

inline Wide widen(uint16x8_t v) { return {vmovl_u16(vget_low_u16(v)), vmovl_high_u16(v)}; }

// Pre-rendered quarter of a round tip, sampled by distance from the centre along each axis.
struct RoundTip {
    void* raw;
    const uint16_t* table() const { return at<const uint16_t*>(raw, 0x8); }
    int size() const { return at<int>(raw, 0x10); }
    int shift() const { return at<int>(raw, 0x14); }
    int64_t scaleX() const { return at<int64_t>(raw, 0x30); }
    int along(long pos, long centre) const { return int(uint64_t(scaleX() * pos - at<int64_t>(raw, centre)) >> 8); }
    int& row() const { return at<int>(raw, 0x48); }
};

inline int absWrap(int v) { return v < 0 ? int(0u - uint32_t(v)) : v; }

// Eight consecutive tip-space x coordinates.
inline int32x4x2_t tipColumns(const RoundTip& tip, long x) {
    const int64_t step = tip.scaleX(), first = step * x - at<int64_t>(tip.raw, 0x38);
    const int64x2_t two = vdupq_n_s64(step * 2);
    const int64x2_t a = {first, first + step}, b = vaddq_s64(a, two), c = vaddq_s64(b, two), d = vaddq_s64(c, two);
    return {{vcombine_s32(vshrn_n_s64(a, 8), vshrn_n_s64(b, 8)), vcombine_s32(vshrn_n_s64(c, 8), vshrn_n_s64(d, 8))}};
}

inline void lookup(const uint16_t* table, int32x4x2_t index, uint32x4x2_t valid, uint16_t out[kStep]) {
    const uint16x8_t ok = vcombine_u16(vmovn_u32(valid.val[0]), vmovn_u32(valid.val[1]));
    if (vmaxvq_u16(ok) == 0) {
        memset(out, 0, kStep * 2);
        return;
    }
    int32_t at8[kStep];
    vst1q_s32(at8, vandq_s32(index.val[0], vreinterpretq_s32_u32(valid.val[0])));
    vst1q_s32(at8 + 4, vandq_s32(index.val[1], vreinterpretq_s32_u32(valid.val[1])));
    for (int k = 0; k < kStep; ++k) out[k] = table[at8[k]];
    vst1q_u16(out, vandq_u16(vld1q_u16(out), ok));
}

// 8-bit image tip with 17.15 fixed-point coordinates.
struct ImageTip {
    const uint8_t* pixels;
    int32x4_t maxU, maxV, strideU, strideV;
    bool clampU, clampV;

    explicit ImageTip(void* self)
        : pixels(at<const uint8_t*>(self, csp::inPlotter(0x238))),
          maxU(vdupq_n_s32(at<int>(self, csp::inPlotter(0x200)))),
          maxV(vdupq_n_s32(at<int>(self, csp::inPlotter(0x204)))),
          strideU(vdupq_n_s32(at<int>(self, csp::inPlotter(0x244)))),
          strideV(vdupq_n_s32(at<int>(self, csp::inPlotter(0x240)))),
          clampU(at<int>(self, csp::inPlotter(0x22c)) != 0),
          clampV(at<int>(self, csp::inPlotter(0x230)) != 0) {}
};

inline int32x4_t limit(int32x4_t v, int32x4_t max, bool clamp, uint32x4_t& valid) {
    const int32x4_t inside = vmaxq_s32(vminq_s32(v, max), vdupq_n_s32(0));
    if (!clamp) valid = vandq_u32(valid, vceqq_s32(inside, v));
    return inside;
}

inline uint32x4_t sample4(const ImageTip& t, int32x4_t u, int32x4_t v) {
    uint32x4_t valid = vdupq_n_u32(~0u);
    const int32x4_t x = vshrq_n_s32(limit(u, t.maxU, t.clampU, valid), 15);
    const int32x4_t y = vshrq_n_s32(limit(v, t.maxV, t.clampV, valid), 15);
    if (vmaxvq_u32(valid) == 0) return valid;
    const int32x4_t index =
        vandq_s32(vmlaq_s32(vmulq_s32(y, t.strideV), x, t.strideU), vreinterpretq_s32_u32(valid));
    const int64x2_t lo = vmovl_s32(vget_low_s32(index)), hi = vmovl_high_s32(index);
    const uint32x4_t raw = {t.pixels[lo[0]], t.pixels[lo[1]], t.pixels[hi[0]], t.pixels[hi[1]]};
    return vandq_u32(raw, valid);
}

// floor(n / 255) for shift 7, floor(n / 1020) for shift 9; exact for every 32-bit n.
template <int Shift>
inline uint32x4_t divide(uint32x4_t n) {
    const uint32x4_t k = vdupq_n_u32(0x80808081u);
    const uint64x2_t lo = vmull_u32(vget_low_u32(n), vget_low_u32(k)), hi = vmull_high_u32(n, k);
    return vshrq_n_u32(vuzp2q_u32(vreinterpretq_u32_u64(lo), vreinterpretq_u32_u64(hi)), Shift);
}

struct Walk {
    uint32_t u, v, du, dv;  // unsigned: CSP lets these wrap
    int32x4_t us(uint32_t i) const { return ramp(u + i * du, du); }
    int32x4_t vs(uint32_t i) const { return ramp(v + i * dv, dv); }
    static int32x4_t ramp(uint32_t first, uint32_t step) {
        const uint32x4_t k = {0, 1, 2, 3};
        return vreinterpretq_s32_u32(vmlaq_n_u32(vdupq_n_u32(first), k, step));
    }
};

inline uint32x4_t twoTaps(const ImageTip& t, const Walk& w, uint32_t i) {
    const int32x4_t u = w.us(i), v = w.vs(i);
    const int32x4_t hu = vdupq_n_s32(int(w.du) / 2), hv = vdupq_n_s32(int(w.dv) / 2);
    return vaddq_u32(sample4(t, u, v), sample4(t, vaddq_s32(u, hu), vaddq_s32(v, hv)));
}

// Row of an image tip: coverage for eight pixels at a time, then the walk is written back for CSP.
struct NearestRow {
    void* self;
    ImageTip tip;
    uint32_t opacity;
    Walk w;

    explicit NearestRow(void* s)
        : self(s), tip(s), opacity(at<uint32_t>(s, csp::inPlotter(0x1e4))),
          w{at<uint32_t>(s, csp::inPlotter(0x208)), at<uint32_t>(s, csp::inPlotter(0x20c)), at<uint32_t>(s, csp::inPlotter(0x210)), at<uint32_t>(s, csp::inPlotter(0x214))} {}
    Wide operator()(int i) const {
        const uint32x4_t a = sample4(tip, w.us(i), w.vs(i)), b = sample4(tip, w.us(i + 4), w.vs(i + 4));
        return {divide<7>(vmulq_n_u32(a, opacity)), divide<7>(vmulq_n_u32(b, opacity))};
    }
    void finish(int count) const { store(self, csp::inPlotter(0x208), w, count); }
    static void store(void* self, long at0, const Walk& w, int count) {
        at<uint32_t>(self, at0) = w.u + uint32_t(count) * w.du;
        at<uint32_t>(self, at0 + 4) = w.v + uint32_t(count) * w.dv;
    }
};

struct SmoothRow {
    void* self;
    ImageTip tip;
    uint32_t opacity;
    Walk top, bottom;

    explicit SmoothRow(void* s)
        : self(s), tip(s), opacity(at<uint32_t>(s, csp::inPlotter(0x1e4))), top(line(s, csp::inPlotter(0x208), csp::inPlotter(0x210))), bottom(line(s, csp::inPlotter(0x218), csp::inPlotter(0x220))) {}
    // Each pixel advances both sample lines by two half steps.
    static Walk line(void* s, long p, long d) {
        return {at<uint32_t>(s, p), at<uint32_t>(s, p + 4), at<uint32_t>(s, d) * 2, at<uint32_t>(s, d + 4) * 2};
    }
    Wide operator()(int i) const {
        const uint32x4_t a = vaddq_u32(twoTaps(tip, top, i), twoTaps(tip, bottom, i));
        const uint32x4_t b = vaddq_u32(twoTaps(tip, top, i + 4), twoTaps(tip, bottom, i + 4));
        return {divide<9>(vmulq_n_u32(a, opacity)), divide<9>(vmulq_n_u32(b, opacity))};
    }
    void finish(int count) const {
        NearestRow::store(self, csp::inPlotter(0x208), top, count);
        NearestRow::store(self, csp::inPlotter(0x218), bottom, count);
    }
};

// One bit per pixel, most significant first.
struct Bitmap {
    const uint8_t* line = nullptr;
    int left;

    Bitmap(void* self, int y) : left(at<int>(self, 0x170)) {
        if (void* b = at<void*>(self, 0x158)) line = at<const uint8_t*>(b, 0x28) + at<int>(b, 0x10) * (y - at<int>(self, 0x174));
    }
    bool has(int x) const { return line[(x - left) >> 3] << ((x - left) & 7) & 0x80; }
};

}  // namespace turbo::rows
