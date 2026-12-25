#include "tips.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>

#include "csp_layout.h"
#include "texture.h"

namespace turbo {

CspTips g_cspTips{};

namespace {

using csp::at;
constexpr int kStep = 8;

struct Wide {
    uint32x4_t lo, hi;
};

inline Wide widen(uint16x8_t v) { return {vmovl_u16(vget_low_u16(v)), vmovl_high_u16(v)}; }

// Destination state shared by every tip loop: a 16-bit coverage row that only ever grows towards `cap`.
struct Stroke {
    uint16_t* dst;
    const uint16_t* floor;  // earlier coverage to start from, or null
    uint32_t cap;
    bool replace;  // take the maximum instead of accumulating

    explicit Stroke(void* self)
        : dst(at<uint16_t*>(at<void*>(self, 0x148), 0x58)),
          floor(at<uint32_t>(self, 0x2a0) ? at<const uint16_t*>(at<void*>(self, 0xf0), 0x58) : nullptr),
          cap(at<uint32_t>(self, 0x1e0)),
          replace(at<uint32_t>(self, 0x1dc) != 0) {}

    // True when pixels i..i+7 cannot take any more paint.
    bool full(int i) const {
        const uint16x8_t now = vld1q_u16(dst + i);
        return vminvq_u16(floor ? vmaxq_u16(now, vld1q_u16(floor + i)) : now) >= cap;
    }
};

inline uint16x8_t deposit(uint16x8_t prev, Wide v, uint32_t cap, bool replace) {
    const Wide p = widen(prev);
    const uint32x4_t c = vdupq_n_u32(cap);
    if (replace)
        return vcombine_u16(vmovn_u32(vmaxq_u32(p.lo, vshrq_n_u32(vmulq_u32(v.lo, c), 15))),
                            vmovn_u32(vmaxq_u32(p.hi, vshrq_n_u32(vmulq_u32(v.hi, c), 15))));
    return vcombine_u16(vmovn_u32(vsraq_n_u32(p.lo, vmulq_u32(vqsubq_u32(c, p.lo), v.lo), 15)),
                        vmovn_u32(vsraq_n_u32(p.hi, vmulq_u32(vqsubq_u32(c, p.hi), v.hi), 15)));
}

// Runs `coverage(i)` (8 pixels starting at pixel i) over the row, skipping groups that are already full.
template <class Coverage>
inline void sweep(const Stroke& s, int count, Coverage coverage) {
    for (int i = 0; i < count; i += kStep) {
        const int n = count - i < kStep ? count - i : kStep;
        uint16_t bufDst[kStep] = {}, bufFloor[kStep] = {};
        uint16_t* dst = s.dst + i;
        const uint16_t* floor = s.floor ? s.floor + i : bufFloor;
        if (n < kStep) {
            memcpy(bufDst, dst, n * 2);
            if (s.floor) memcpy(bufFloor, floor, n * 2);
            dst = bufDst;
            floor = bufFloor;
        }
        const uint16x8_t old = vld1q_u16(dst);
        const uint16x8_t prev = s.floor ? vmaxq_u16(old, vld1q_u16(floor)) : old;
        const bool full = vminvq_u16(prev) >= s.cap;
        vst1q_u16(dst, full ? prev : deposit(prev, coverage(i), s.cap, s.replace));
        if (n < kStep) memcpy(s.dst + i, bufDst, n * 2);
    }
}

inline Wide scale(const uint16_t table[kStep], uint32_t opacity) {
    const Wide t = widen(vld1q_u16(table));
    return {vshrq_n_u32(vmulq_n_u32(t.lo, opacity), 15), vshrq_n_u32(vmulq_n_u32(t.hi, opacity), 15)};
}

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
        : pixels(at<const uint8_t*>(self, 0x238)),
          maxU(vdupq_n_s32(at<int>(self, csp::inPlotter(0x200)))),
          maxV(vdupq_n_s32(at<int>(self, csp::inPlotter(0x204)))),
          strideU(vdupq_n_s32(at<int>(self, 0x244))),
          strideV(vdupq_n_s32(at<int>(self, 0x240))),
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
        : self(s), tip(s), opacity(at<uint32_t>(s, 0x1e4)),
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
        : self(s), tip(s), opacity(at<uint32_t>(s, 0x1e4)), top(line(s, csp::inPlotter(0x208), csp::inPlotter(0x210))), bottom(line(s, csp::inPlotter(0x218), csp::inPlotter(0x220))) {}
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

template <class Row>
void imageTip(void* self, int left, int right) {
    const int count = right - left + 1;
    if (count <= 0) return;
    const Row row(self);
    Stroke s(self);
    s.replace = false;
    sweep(s, count, row);
    row.finish(count);
}

// One bit per pixel, most significant first.
struct Bitmap {
    const uint8_t* line = nullptr;
    int left;

    Bitmap(void* self, int y) : left(at<int>(self, 0x170)) {
        if (void* b = at<void*>(self, 0x158)) line = at<const uint8_t*>(b, 0x28) + at<int>(b, 0x10) * (y - at<int>(self, 0x174));
    }
    bool has(int x) const { return line[(x - left) >> 3] << ((x - left) & 7) & 0x80; }
};

template <class Row>
void imageTipFull(void* self, int left, int right, int y, ImageTipFn csp) {
    // Coloured tips and tips stored as tiles are left to CSP.
    if (!at<int>(self, 0x90) || at<int>(self, csp::inPlotter(0x228)) & 0x30) return csp(self, left, right, y);
    const int count = right - left + 1;
    if (count <= 0) return;
    const Row row(self);
    const Bitmap selected(self, y);
    void* texture = at<int>(self, 0x1e8) ? at<void*>(self, 0x38) : nullptr;
    const Stroke whole(self);
    constexpr int kChunk = 64;
    uint32_t coverage[kChunk + kStep], textured[kChunk + kStep];
    for (int start = 0; start < count; start += kChunk) {
        const int n = std::min(kChunk, count - start);
        bool open = false;
        for (int i = 0; i < n; i += kStep) {
            const bool full = i + kStep <= n && whole.full(start + i);
            open |= !full;
            const Wide v = full ? Wide{vdupq_n_u32(0), vdupq_n_u32(0)} : row(start + i);
            vst1q_u32(coverage + i, v.lo);
            vst1q_u32(coverage + i + 4, v.hi);
        }
        if (selected.line)
            for (int i = 0; i < n; ++i) coverage[i] = selected.has(left + start + i) ? coverage[i] : 0;
        if (texture && open) {
            textureRow(texture, left + start, y, n, coverage, textured);
            for (int i = 0; i < n; ++i) coverage[i] = coverage[i] ? textured[i] : 0;
        }
        Stroke s = whole;
        s.dst += start;
        if (s.floor) s.floor += start;
        sweep(s, n, [&](int i) { return Wide{vld1q_u32(coverage + i), vld1q_u32(coverage + i + 4)}; });
    }
    row.finish(count);
}

}  // namespace

void tipSolid(void* self, int left, int right, int, unsigned opacity) {
    const Stroke s(self);
    const Wide v{vdupq_n_u32(opacity), vdupq_n_u32(opacity)};
    sweep(s, right - left + 1, [&](int) { return v; });
}

void tipRound(void* self, int left, int right, int y, unsigned opacity) {
    const RoundTip tip{at<void*>(self, 0x8)};
    const int row = absWrap(tip.along(y, 0x40));
    if (tip.size() <= row) return;
    tip.row() = row << tip.shift();
    const uint16_t* line = tip.table() + tip.row();
    const int32x4_t size = vdupq_n_s32(tip.size());
    sweep(Stroke(self), right - left + 1, [&](int i) {
        int32x4x2_t x = tipColumns(tip, long(left) + i);
        x = {{vabsq_s32(x.val[0]), vabsq_s32(x.val[1])}};
        uint16_t out[kStep];
        lookup(line, x, {{vcltq_s32(x.val[0], size), vcltq_s32(x.val[1], size)}}, out);
        return scale(out, opacity);
    });
}

void tipRoundRotated(void* self, int left, int right, int y, unsigned opacity) {
    const RoundTip tip{at<void*>(self, 0x8)};
    const int row = tip.row() = tip.along(y, 0x40);
    const int32x4_t xx = vdupq_n_s32(at<int>(tip.raw, 0x4c)), yx = vdupq_n_s32(at<int>(tip.raw, 0x54));
    const int32x4_t xy = vdupq_n_s32(int(uint32_t(at<int>(tip.raw, 0x50)) * uint32_t(row)));
    const int32x4_t yy = vdupq_n_s32(int(uint32_t(at<int>(tip.raw, 0x58)) * uint32_t(row)));
    const int32x4_t size = vdupq_n_s32(tip.size()), shift = vdupq_n_s32(tip.shift());
    sweep(Stroke(self), right - left + 1, [&](int i) {
        const int32x4x2_t x = tipColumns(tip, long(left) + i);
        int32x4x2_t index;
        uint32x4x2_t valid;
        for (int k = 0; k < 2; ++k) {
            const int32x4_t c = vshrq_n_s32(vabsq_s32(vmlaq_s32(xy, x.val[k], xx)), 8);
            const int32x4_t r = vshrq_n_s32(vabsq_s32(vmlaq_s32(yy, x.val[k], yx)), 8);
            valid.val[k] = vandq_u32(vcltq_s32(c, size), vcltq_s32(r, size));
            index.val[k] = vaddq_s32(vshlq_s32(r, shift), c);
        }
        uint16_t out[kStep];
        lookup(tip.table(), index, valid, out);
        return scale(out, opacity);
    });
}

void tipImageNearest(void* self, int left, int right) { imageTip<NearestRow>(self, left, right); }
void tipImageSmooth(void* self, int left, int right) { imageTip<SmoothRow>(self, left, right); }

void tipImageNearestFull(void* self, int left, int right, int y) { imageTipFull<NearestRow>(self, left, right, y, g_cspTips.nearestFull); }
void tipImageSmoothFull(void* self, int left, int right, int y) { imageTipFull<SmoothRow>(self, left, right, y, g_cspTips.smoothFull); }

}  // namespace turbo
