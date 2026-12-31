#include "mix.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>

#include "csp_layout.h"
#include "dressed.h"
#include "perceptual.h"
#include "pixels.h"
#include "round_rows.h"
#include "texture.h"
#include "tip_pixels.h"
#include "tip_rows.h"

namespace turbo {

MixOriginals g_cspMix{};

namespace {

using namespace rows;
// One row of the layer: coverage, colour (three of four channels) and, for some brushes, the stroke mask.
class Row {
public:
    explicit Row(void* self, bool withMask = true)
        : alpha_(plane(at<void*>(self, 0x150), 0x58)), colour_(plane(at<void*>(self, 0x150), 0x60)),
          mask_(withMask ? plane(at<void*>(self, 0x148), 0x58) : nullptr),
          load_(at<uint32_t>(self, csp::inPlotter(0x258))), brush_{at<uint32_t>(self, csp::inPlotter(0x254)), at<uint32_t>(self, csp::inPlotter(0x250)), at<uint32_t>(self, csp::inPlotter(0x24c))},
          totals_{at<void*>(self, 0x20)} {
        if (!mixesPerceptually(self) && !totals_.perceptual()) return;
        void* const tables = curveTables();
        if (totals_.perceptual()) sumCurve_ = ColourCurve::to(tables, totals_.linearity());
        if (!mixesPerceptually(self)) return;
        to_ = ColourCurve::to(tables, linearity(self));
        back_ = ColourCurve::back(tables, linearity(self));
        sameCurve_ = totals_.perceptual() && totals_.linearity() == linearity(self);
        const Wide brush[3] = {even(brush_[2]), even(brush_[1]), even(brush_[0])};
        to_.apply(brush, brushThere_);
    }

    // Starts from an earlier state of the layer wherever that has more paint.
    void startFrom(void* self) {
        if (!at<int>(self, csp::inPlotter(0x2a0))) return;
        oldAlpha_ = plane(at<void*>(self, 0x120), 0x58);
        oldColour_ = plane(at<void*>(self, 0x120), 0x60);
        if (mask_) oldMask_ = plane(at<void*>(self, 0xf0), 0x58);
    }

    // `everywhere` also visits pixels that get no paint, which CSP does for tips of one strength.
    void paint(int from, const uint32_t* coverage, int count, bool everywhere = false) {
        for (int i = 0; i < count; i += kStep) {
            const int n = std::min(kStep, count - i);
            if (n == kStep) step(coverage + i, everywhere ? vdupq_n_u16(0xffff) : vdupq_n_u16(0), alpha_, colour_, mask_, from + i);
            else rest(from + i, coverage + i, n, everywhere);
        }
    }

    void finish() const {
        for (int k = 0; k < 4; ++k) at<uint64_t>(totals_.raw, 0x8 + 8 * k) += vaddvq_u64(sums_[k]);
        at<int>(totals_.raw, 0x28) += count_;
    }

private:
    // The end of a row: works on copies, so that nothing beyond it is touched.
    void rest(int x, const uint32_t* coverage, int n, bool everywhere) {
        static constexpr uint16_t kFirst[2 * kStep] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
        uint32_t w[kStep] = {};
        uint16_t alpha[kStep] = {}, colour[4 * kStep] = {}, mask[kStep] = {}, oldAlpha[kStep] = {}, oldColour[4 * kStep] = {}, oldMask[kStep] = {};
        memcpy(w, coverage, size_t(n) * 4);
        memcpy(alpha, alpha_ + x, size_t(n) * 2);
        memcpy(colour, colour_ + 4 * x, size_t(n) * 8);
        if (mask_) memcpy(mask, mask_ + x, size_t(n) * 2);
        if (oldAlpha_) memcpy(oldAlpha, oldAlpha_ + x, size_t(n) * 2), memcpy(oldColour, oldColour_ + 4 * x, size_t(n) * 8);
        if (oldMask_) memcpy(oldMask, oldMask_ + x, size_t(n) * 2);
        Row copy = *this;
        if (oldAlpha_) copy.oldAlpha_ = oldAlpha, copy.oldColour_ = oldColour;
        if (oldMask_) copy.oldMask_ = oldMask;
        copy.step(w, everywhere ? vld1q_u16(kFirst + kStep - n) : vdupq_n_u16(0), alpha, colour, mask_ ? mask : nullptr, 0);
        std::copy(copy.sums_, copy.sums_ + 4, sums_);
        count_ = copy.count_;
        memcpy(alpha_ + x, alpha, size_t(n) * 2);
        memcpy(colour_ + 4 * x, colour, size_t(n) * 8);
        if (mask_) memcpy(mask_ + x, mask, size_t(n) * 2);
    }

    // Pixels are visited where they get paint, or where `always` is set.
    inline void step(const uint32_t* coverage, uint16x8_t always, uint16_t* alphas, uint16_t* colours, uint16_t* masks, int x) {
        const Wide w{vld1q_u32(coverage), vld1q_u32(coverage + 4)};
        const uint16x8_t visited = vorrq_u16(always, vcombine_u16(vmovn_u32(vtstq_u32(w.lo, w.lo)), vmovn_u32(vtstq_u32(w.hi, w.hi))));
        const bool any = vmaxvq_u16(visited) != 0;
        if (!any && !oldAlpha_) return;
        uint16x8_t a = vld1q_u16(alphas + x);
        uint16x8x4_t c = vld4q_u16(colours + 4 * x);
        if (oldAlpha_) {
            const uint16x8_t before = vld1q_u16(oldAlpha_ + x), more = vcltq_u16(a, before);
            const uint16x8x4_t was = vld4q_u16(oldColour_ + 4 * x);
            a = vmaxq_u16(a, before);
            for (int k = 0; k < 3; ++k) c.val[k] = vbslq_u16(more, was.val[k], c.val[k]);
            if (masks && oldMask_) vst1q_u16(masks + x, vmaxq_u16(vld1q_u16(masks + x), vld1q_u16(oldMask_ + x)));
        }
        if (any) {
            // Colours of empty pixels mean nothing and are not looked up.
            const uint16x8_t weight = vandq_u16(a, visited), painted = vtstq_u16(weight, weight);
            Wide there[3];
            if (sumCurve_) sumCurve_.apply(from(c, painted).c, there);
            else if (to_) to_.apply(from(c, painted).c, there);
            sumCurve_ ? addUp(weight, there) : addUp(weight, c);
            count_ += vaddvq_u16(vshrq_n_u16(visited, 15));
            if (sumCurve_ && to_ && !sameCurve_) to_.apply(from(c, painted).c, there);
            mix(w, visited, a, c, there);
        }
        vst1q_u16(alphas + x, a);
        vst4q_u16(colours + 4 * x, c);
        if (any && masks) {
            const Wide now = widen(a);
            const Wide m{vshrq_n_u32(vmulq_u32(w.lo, now.lo), 16), vshrq_n_u32(vmulq_u32(w.hi, now.hi), 16)};
            vst1q_u16(masks + x, vmaxq_u16(vld1q_u16(masks + x), narrow(m)));
        }
    }

    static inline Colours from(const uint16x8x4_t& c, uint16x8_t where) {
        return {{widen(vandq_u16(c.val[2], where)), widen(vandq_u16(c.val[1], where)), widen(vandq_u16(c.val[0], where))}};
    }

    inline void addUp(uint16x8_t weight, const Wide there[3]) {
        sums_[0] = vpadalq_u32(sums_[0], vpaddlq_u16(weight));
        const Wide by = widen(weight);
        for (int k = 0; k < 3; ++k) sums_[k + 1] = vpadalq_u32(vpadalq_u32(sums_[k + 1], vmulq_u32(there[k].lo, by.lo)), vmulq_u32(there[k].hi, by.hi));
    }

    inline void addUp(uint16x8_t weight, const uint16x8x4_t& c) {
        sums_[0] = vpadalq_u32(sums_[0], vpaddlq_u16(weight));
        for (int k = 0; k < 3; ++k) {
            const uint16x8_t v = c.val[2 - k];
            sums_[k + 1] = vpadalq_u32(sums_[k + 1], vmull_u16(vget_low_u16(v), vget_low_u16(weight)));
            sums_[k + 1] = vpadalq_u32(sums_[k + 1], vmull_high_u16(v, weight));
        }
    }

    // How much of the mixture is what was there before: floor((a << 15) / (a + added)), 0 on an empty pixel.
    // Both numbers are exact as floats; the quotient can only be rounded up to the next whole number.
    static inline uint32x4_t kept(uint32x4_t a, uint32x4_t added) {
        const uint32x4_t top = vshlq_n_u32(a, 15), all = vaddq_u32(a, added);
        const uint32x4_t q = vcvtq_u32_f32(vdivq_f32(vcvtq_f32_u32(top), vcvtq_f32_u32(all)));
        return vaddq_u32(q, vcgtq_u32(vmulq_u32(q, all), top));
    }

    // Pixels that already have the brush's colour keep it: the way there and back would change it a little.
    inline void mixThere(Wide keep, Wide take, uint16x8_t visited, uint16x8x4_t& c, const Wide there[3]) const {
        uint16x8_t same = vceqzq_u16(narrow(take));
        uint16x8_t equal = vdupq_n_u16(0xffff);
        for (int k = 0; k < 3; ++k) equal = vandq_u16(equal, vceqq_u16(c.val[k], vdupq_n_u16(uint16_t(brush_[k]))));
        same = vorrq_u16(same, equal);
        const uint16x8_t fresh = vceqzq_u16(narrow(keep)), move = vandq_u16(visited, vbicq_u16(vmvnq_u16(same), fresh));
        if (vmaxvq_u16(move)) {
            Wide mixed[3], result[3];
            for (int k = 0; k < 3; ++k) mixed[k] = between(keep, there[k], take, brushThere_[k]);
            back_.apply(mixed, result);
            for (int k = 0; k < 3; ++k) c.val[k] = vbslq_u16(move, narrow(result[2 - k]), c.val[k]);
        }
        for (int k = 0; k < 3; ++k) c.val[k] = vbslq_u16(vandq_u16(visited, fresh), vdupq_n_u16(uint16_t(brush_[k])), c.val[k]);
    }

    inline void mix(Wide w, uint16x8_t visited, uint16x8_t& a, uint16x8x4_t& c, const Wide there[3]) const {
        const uint32x4_t one = vdupq_n_u32(kOne);
        const Wide before = widen(a), paint{vmulq_n_u32(w.lo, load_), vmulq_n_u32(w.hi, load_)};
        const Wide keep{kept(before.lo, vshrq_n_u32(paint.lo, 15)), kept(before.hi, vshrq_n_u32(paint.hi, 15))};
        const Wide take{vsubq_u32(one, keep.lo), vsubq_u32(one, keep.hi)};
        if (to_) mixThere(keep, take, visited, c, there);
        else
            for (int k = 0; k < 3; ++k) c.val[k] = vbslq_u16(visited, narrow(between(keep, widen(c.val[k]), take, even(brush_[k]))), c.val[k]);
        const Wide after{vrshrq_n_u32(vmlaq_u32(paint.lo, vsubq_u32(one, w.lo), before.lo), 15),
                         vrshrq_n_u32(vmlaq_u32(paint.hi, vsubq_u32(one, w.hi), before.hi), 15)};
        a = vbslq_u16(visited, narrow(after), a);
    }

    uint16_t *alpha_, *colour_, *mask_;
    const uint16_t *oldAlpha_ = nullptr, *oldColour_ = nullptr, *oldMask_ = nullptr;
    uint32_t load_, brush_[3];
    Totals totals_;
    ColourCurve sumCurve_, to_, back_;  // set for perceptual mixing
    bool sameCurve_ = false;
    Wide brushThere_[3] = {};
    uint64x2_t sums_[4] = {};
    int count_ = 0;
};

bool ready(void* self) { return (!mixesPerceptually(self) && !Totals{at<void*>(self, 0x20)}.perceptual()) || curveTables(); }

template <class Tip>
void paintTip(void* self, int left, int count, int y, const Tip& tip) {
    const Bitmap selected(self, y);
    void* const texture = textureOf(self);
    Row row(self);
    row.startFrom(self);
    uint32_t coverage[kChunk + kStep], in[kChunk + kStep];
    for (int start = 0; start < count; start += kChunk) {
        const int n = std::min(kChunk, count - start);
        uint32x4_t some = vdupq_n_u32(0);
        for (int i = 0; i < n; i += kStep) {
            const Wide v = tip.coverage(start + i);
            vst1q_u32(coverage + i, v.lo);
            vst1q_u32(coverage + i + 4, v.hi);
            some = vorrq_u32(some, vorrq_u32(v.lo, v.hi));
        }
        if (vmaxvq_u32(some)) {
            // CSP asks the texture about unselected pixels too, but not about those outside the tip.
            for (int i = 0; i < n; ++i) in[i] = !selected.line || selected.has(left + start + i) ? coverage[i] : 0;
            if (texture) {
                uint32_t out[kChunk];
                textureRow(texture, left + start, y, n, in, out);
                for (int i = 0; i < n; ++i) in[i] = coverage[i] ? out[i] : 0;
            }
            row.paint(start, in, n);
        } else {
            row.paint(start, coverage, n);
        }
    }
    row.finish();
    tip.finish(count);
}

// Only adds up what is under the dab.
class Under {
public:
    explicit Under(void* self) : sums_(self), alpha_(plane(at<void*>(self, 0x150), 0x58)), colour_(plane(at<void*>(self, 0x150), 0x60)) {
        if (at<int>(self, csp::inPlotter(0x2a0))) oldAlpha_ = plane(at<void*>(self, 0x120), 0x58), oldColour_ = plane(at<void*>(self, 0x120), 0x60);
    }
    // CSP counts empty pixels of the earlier state for round tips, but not for others.
    void add(int i, int n, const uint32_t* coverage, bool countsEmpty) {
        uint32_t w[kStep] = {};
        memcpy(w, coverage, size_t(n) * 4);
        const uint16x8_t visited = some(load(w));
        if (oldAlpha_) {
            const uint16x8_t before = ones(oldAlpha_ + i, n);
            sums_.visit(countsEmpty ? visited : vtstq_u16(before, before));
            one(before, oldColour_, i, n);
        }
        sums_.visit(visited);
        one(vandq_u16(ones(alpha_ + i, n), visited), colour_, i, n);
    }
    void finish() const { sums_.finish(); }

private:
    void one(uint16x8_t alpha, const uint16_t* colours, int i, int n) {
        const uint16x8x4_t c = fours(colours + 4 * i, n);
        const uint16x8_t on = vtstq_u16(alpha, alpha);  // colours of empty pixels mean nothing
        const auto part = [&](int k) { return widen(vandq_u16(c.val[k], on)); };
        sums_.weigh(widen(alpha));
        sums_.add(widen(alpha), {{part(2), part(1), part(0)}});
    }
    Sums sums_;
    const uint16_t *alpha_, *colour_, *oldAlpha_ = nullptr, *oldColour_ = nullptr;
};

bool onColours(void* self) { return at<int>(at<void*>(self, 0x150), 0x80) & 0x20; }

}  // namespace

void mixSumRound(void* self, int left, int right, int y) {
    // With a selection CSP reads the earlier state one step behind.
    if (!ready(self) || !onColours(self) || (at<void*>(self, 0x158) && at<int>(self, csp::inPlotter(0x2a0)))) return g_cspMix.sumRound(self, left, right, y);
    const Dress dress(self, left, y);
    Under under(self);
    uint32_t on[kChunk];
    for (int start = 0, count = right - left + 1; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        std::fill_n(on, kChunk, 1u);
        dress.select(start, size, on);
        for (int i = 0; i < size; i += kStep) under.add(start + i, std::min(kStep, size - i), on + i, true);
    }
    under.finish();
}

void mixSumTip(void* self, int left, int right, int y) {
    if (!ready(self) || !onColours(self)) return g_cspMix.sumTip(self, left, right, y);
    if (right < left) return;
    withCoverage(self, [&](const auto& tip) {
        const Dress dress(self, left, y);
        Under under(self);
        const int count = right - left + 1;
        uint32_t coverage[kChunk];
        for (int start = 0; start < count; start += kChunk) {
            const int size = std::min(kChunk, count - start);
            for (int i = 0; i < size; i += kStep) store(coverage + i, tip.coverage(start + i));
            dress.select(start, size, coverage);
            for (int i = 0; i < size; i += kStep) under.add(start + i, std::min(kStep, size - i), coverage + i, false);
        }
        under.finish();
        tip.finish(count);
    });
}

void mixTip(void* self, int left, int right, int y) {
    if (!ready(self)) return g_cspMix.tip(self, left, right, y);
    if (right < left) return;
    withCoverage(self, [&](const auto& tip) { paintTip(self, left, right - left + 1, y, tip); });
}

void mixRound(void* self, int left, int right, int y, int strength) {
    if (!ready(self)) return g_cspMix.round(self, left, right, y, strength);
    const RoundCoverage tip(self, y, uint32_t(strength));
    if (tip.outside() || right < left) return;
    const Bitmap selected(self, y);
    void* const texture = textureOf(self);
    Row row(self);
    const int count = right - left + 1;
    uint32_t coverage[kChunk], out[kChunk];
    for (int start = 0; start < count; start += kChunk) {
        const int n = std::min(kChunk, count - start);
        tip.read(left + start, n, coverage);
        if (selected.line)
            for (int i = 0; i < n; ++i) coverage[i] = selected.has(left + start + i) ? coverage[i] : 0;
        if (texture) textureRow(texture, left + start, y, n, coverage, out);
        row.paint(start, texture ? out : coverage, n);
    }
    row.finish();
}

void mixSolid(void* self, int left, int right, int y, int strength) {
    if (!ready(self)) return g_cspMix.solid(self, left, right, y, strength);
    if (right < left) return;
    Row row(self, false);
    row.startFrom(self);
    uint32_t coverage[kChunk];
    std::fill_n(coverage, kChunk, uint32_t(strength));
    for (int start = 0, count = right - left + 1; start < count; start += kChunk) row.paint(start, coverage, std::min(kChunk, count - start), true);
    row.finish();
}

}  // namespace turbo
