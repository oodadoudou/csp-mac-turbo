#pragma once
// Arithmetic shared by the brush rows that carry colours, eight pixels at a time. Colours are listed red, green, blue.
#include <arm_neon.h>
#include <cstdint>
#include <cstring>

#include "csp_layout.h"
#include "perceptual.h"
#include "tip_rows.h"

namespace turbo::rows {

constexpr uint32_t kOne = 0x8000;
constexpr int kChunk = 64;

struct Colours {
    Wide c[3];
};

inline uint16x8_t narrow(Wide v) { return vcombine_u16(vmovn_u32(v.lo), vmovn_u32(v.hi)); }
inline Wide even(uint32_t v) { return {vdupq_n_u32(v), vdupq_n_u32(v)}; }
inline Colours evenly(uint32_t r, uint32_t g, uint32_t b) { return {{even(r), even(g), even(b)}}; }
inline Wide choose(uint16x8_t where, Wide a, Wide b) {
    const int16x8_t w = vreinterpretq_s16_u16(where);
    return {vbslq_u32(vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(w))), a.lo, b.lo), vbslq_u32(vreinterpretq_u32_s32(vmovl_high_s16(w)), a.hi, b.hi)};
}
inline Colours choose(uint16x8_t where, const Colours& a, const Colours& b) { return {{choose(where, a.c[0], b.c[0]), choose(where, a.c[1], b.c[1]), choose(where, a.c[2], b.c[2])}}; }
inline uint16x8_t some(Wide v) { return vcombine_u16(vmovn_u32(vtstq_u32(v.lo, v.lo)), vmovn_u32(vtstq_u32(v.hi, v.hi))); }

inline uint16_t* plane(void* iterator, int offset) { return iterator ? at<uint16_t*>(iterator, offset) : nullptr; }
inline void* textureOf(void* self) { return at<int>(self, csp::inPlotter(0x1e8)) ? at<void*>(self, 0x38) : nullptr; }

// (keep * a + take * b) / 0x8000, rounded.
inline Wide between(Wide keep, Wide a, Wide take, Wide b) {
    return {vrshrq_n_u32(vmlaq_u32(vmulq_u32(keep.lo, a.lo), take.lo, b.lo), 15), vrshrq_n_u32(vmlaq_u32(vmulq_u32(keep.hi, a.hi), take.hi, b.hi), 15)};
}

// floor(n / d) for quotients up to 0x8000; anything where d is 0.
inline uint32x4_t quotient(uint32x4_t n, uint32x4_t d) {
    const uint32x4_t q = vcvtq_u32_f32(vdivq_f32(vcvtq_f32_u32(n), vcvtq_f32_u32(d)));
    const uint32x4_t down = vcgtq_u32(vmulq_u32(q, d), n);  // the float quotient is at most one off
    const uint32x4_t p = vaddq_u32(q, down);
    return vsubq_u32(p, vcgeq_u32(vsubq_u32(n, vmulq_u32(p, d)), d));
}

// Null until CSP has worked out its curves.
inline void* curveTables() { return address::mixCurves ? *csp::function<void**>(address::mixCurves) : nullptr; }
inline bool mixesPerceptually(void* self) { return at<int>(self, csp::inPlotter(0x1f0)) == 1; }
inline int linearity(void* self) { return at<int>(self, csp::inPlotter(0x1f4)); }

// Mixes two colours, plainly or CSP's perceptual way.
class Mixer {
public:
    Mixer() = default;
    static Mixer perceptual(int linearity) {
        Mixer m;
        m.to_ = ColourCurve::to(curveTables(), linearity);
        m.back_ = ColourCurve::back(curveTables(), linearity);
        return m;
    }
    explicit operator bool() const { return bool(to_); }

    // What a colour becomes on the way there.
    void convert(const Colours& c, Wide out[3]) const { to_.apply(c.c, out); }

    // `converted` is what convert() makes of `b`, when that is known already.
    Colours operator()(Wide keep, const Colours& a, Wide take, const Colours& b, const Wide* converted = nullptr) const {
        Colours out;
        if (!to_) {
            for (int k = 0; k < 3; ++k) out.c[k] = between(keep, a.c[k], take, b.c[k]);
            return out;
        }
        const Plain plain(keep, a, take, b);
        if (plain.everywhere()) return plain(a, b, a);
        Wide x[3];
        const Wide* y = converted ? converted : taken_.converted(to_, b);
        to_.apply(a.c, x);
        for (int k = 0; k < 3; ++k) x[k] = between(keep, x[k], take, y[k]);
        back_.apply(x, out.c);
        return plain(a, b, out);
    }

    // The same for weights that do not add up to 0x8000; the plain way rounds down then.
    Colours weighted(uint32_t keep, const Colours& a, uint32_t take, const Colours& b) const {
        Colours out;
        const uint32_t all = keep + take;
        if (!to_) {
            for (int k = 0; k < 3; ++k) out.c[k] = part(a.c[k], keep, b.c[k], take, all, 0);
            return out;
        }
        const Plain plain(even(keep), a, even(take), b);
        if (plain.everywhere()) return plain(a, b, a);
        Wide x[3];
        const Wide* y = taken_.converted(to_, b);
        to_.apply(a.c, x);
        for (int k = 0; k < 3; ++k) x[k] = part(x[k], keep, y[k], take, all, all >> 1);
        back_.apply(x, out.c);
        return plain(a, b, out);
    }

private:
    // The way there and back changes a colour a little, so CSP leaves it out where nothing is mixed.
    struct Plain {
        Wide first, second;  // where the result is simply one of the two colours
        Plain(Wide keep, const Colours& a, Wide take, const Colours& b) {
            Wide same = even(~0u);
            for (int k = 0; k < 3; ++k) same = {vandq_u32(same.lo, vceqq_u32(a.c[k].lo, b.c[k].lo)), vandq_u32(same.hi, vceqq_u32(a.c[k].hi, b.c[k].hi))};
            first = {vorrq_u32(same.lo, vceqzq_u32(take.lo)), vorrq_u32(same.hi, vceqzq_u32(take.hi))};
            second = {vceqzq_u32(keep.lo), vceqzq_u32(keep.hi)};
        }
        bool everywhere() const { return vminvq_u32(vandq_u32(vorrq_u32(first.lo, second.lo), vorrq_u32(first.hi, second.hi))) == ~0u; }
        Colours operator()(const Colours& a, const Colours& b, const Colours& mixed) const {
            Colours out;
            for (int k = 0; k < 3; ++k)
                out.c[k] = {vbslq_u32(second.lo, b.c[k].lo, vbslq_u32(first.lo, a.c[k].lo, mixed.c[k].lo)), vbslq_u32(second.hi, b.c[k].hi, vbslq_u32(first.hi, a.c[k].hi, mixed.c[k].hi))};
            return out;
        }
    };
    static Wide part(Wide a, uint32_t keep, Wide b, uint32_t take, uint32_t all, uint32_t extra) {
        const auto one = [&](uint32x4_t p, uint32x4_t q) {
            const uint32x4_t n = vaddq_u32(vmlaq_n_u32(vmulq_n_u32(p, keep), q, take), vdupq_n_u32(extra));
            const float64x2_t d = vdupq_n_f64(all);
            const uint64x2_t lo = vcvtq_u64_f64(vdivq_f64(vcvtq_f64_u64(vmovl_u32(vget_low_u32(n))), d)), hi = vcvtq_u64_f64(vdivq_f64(vcvtq_f64_u64(vmovl_high_u32(n)), d));
            return vcombine_u32(vmovn_u64(lo), vmovn_u64(hi));
        };
        return {one(a.lo, b.lo), one(a.hi, b.hi)};
    }

    // Paint is mostly the same colour from one pixel to the next, and converting it is most of the work. A mixer belongs to one thread.
    struct Last {
        Colours colour;
        Wide result[3];
        bool known = false;
        const Wide* converted(const ColourCurve& curve, const Colours& c) {
            if (!known || !same(colour, c)) curve.apply(c.c, result), colour = c, known = true;
            return result;
        }
        static bool same(const Colours& a, const Colours& b) {
            uint32x4_t differ = vdupq_n_u32(0);
            for (int k = 0; k < 3; ++k) differ = vorrq_u32(differ, vorrq_u32(veorq_u32(a.c[k].lo, b.c[k].lo), veorq_u32(a.c[k].hi, b.c[k].hi)));
            return vmaxvq_u32(differ) == 0;
        }
    };

    ColourCurve to_, back_;
    mutable Last taken_;
};

// Weighted sums of the colours under the dab; CSP derives the colour of the next dab from them.
struct Totals {
    void* raw;
    bool perceptual() const { return at<int>(raw, 0x40) == 1; }
    int linearity() const { return at<int>(raw, 0x44); }
};

class Sums {
public:
    explicit Sums(void* self, bool grey = false) : totals_{at<void*>(self, 0x20)} {
        if (!grey && totals_.perceptual()) curve_ = ColourCurve::to(curveTables(), totals_.linearity());
    }
    void visit(uint16x8_t where) { count_ += vaddvq_u16(vshrq_n_u16(where, 15)); }
    void weigh(Wide w) { add(sums_[0], w); }
    void add(Wide w, const Colours& c) {
        if (vmaxvq_u32(vorrq_u32(w.lo, w.hi)) == 0) return;
        Wide there[3];
        const Wide* v = c.c;
        if (curve_) curve_.apply(c.c, there), v = there;
        for (int k = 0; k < 3; ++k) add(sums_[k + 1], {vmulq_u32(v[k].lo, w.lo), vmulq_u32(v[k].hi, w.hi)});
    }
    void finish() const {
        for (int k = 0; k < 4; ++k) at<uint64_t>(totals_.raw, 0x8 + 8 * k) += vaddvq_u64(sums_[k]);
        at<int>(totals_.raw, 0x28) += count_;
    }

private:
    static void add(uint64x2_t& sum, Wide v) { sum = vpadalq_u32(vpadalq_u32(sum, v.lo), v.hi); }
    Totals totals_;
    ColourCurve curve_;
    uint64x2_t sums_[4] = {};
    int count_ = 0;
};

// Whether everything perceptual mixing needs is there.
inline bool curvesReady(void* self) {
    void* const totals = at<void*>(self, 0x20);
    return (!at<int>(self, csp::inPlotter(0x1f0)) && !(totals && Totals{totals}.perceptual())) || curveTables();
}

// Up to eight pixels of a row; what is beyond its end is neither read nor written.
template <class T, int Per = 1>
struct Padded {
    T values[Per * kStep] = {};
    Padded(const T* from, int n) { memcpy(values, from, size_t(n) * sizeof(T) * Per); }
};
inline uint16x8_t ones(const uint16_t* p, int n) {
    if (n == kStep) return vld1q_u16(p);
    const Padded<uint16_t> end(p, n);
    return vld1q_u16(end.values);
}
inline uint16x8_t ones(const uint8_t* p, int n) {
    if (n == kStep) return vmovl_u8(vld1_u8(p));
    const Padded<uint8_t> end(p, n);
    return vmovl_u8(vld1_u8(end.values));
}
inline uint16x8x4_t fours(const uint16_t* p, int n) {
    if (n == kStep) return vld4q_u16(p);
    const Padded<uint16_t, 4> end(p, n);
    return vld4q_u16(end.values);
}
inline uint16x8x4_t fours(const uint8_t* p, int n) {
    uint8x8x4_t v;
    if (n == kStep) {
        v = vld4_u8(p);
    } else {
        const Padded<uint8_t, 4> end(p, n);
        v = vld4_u8(end.values);
    }
    return {{vmovl_u8(v.val[0]), vmovl_u8(v.val[1]), vmovl_u8(v.val[2]), vmovl_u8(v.val[3])}};
}
inline void putOnes(uint16_t* p, int n, uint16x8_t v) {
    if (n == kStep) return vst1q_u16(p, v);
    uint16_t end[kStep];
    vst1q_u16(end, v);
    memcpy(p, end, size_t(n) * 2);
}
inline void putFours(uint16_t* p, int n, uint16x8x4_t v) {
    if (n == kStep) return vst4q_u16(p, v);
    uint16_t end[4 * kStep];
    vst4q_u16(end, v);
    memcpy(p, end, size_t(n) * 8);
}
inline void putFours(uint8_t* p, int n, uint16x8x4_t v) {
    const uint8x8x4_t b = {{vmovn_u16(v.val[0]), vmovn_u16(v.val[1]), vmovn_u16(v.val[2]), vmovn_u16(v.val[3])}};
    if (n == kStep) return vst4_u8(p, b);
    uint8_t end[4 * kStep];
    vst4_u8(end, b);
    memcpy(p, end, size_t(n) * 4);
}
inline Colours coloursOf(const uint16x8x4_t& v) { return {{widen(v.val[2]), widen(v.val[1]), widen(v.val[0])}}; }

}  // namespace turbo::rows
