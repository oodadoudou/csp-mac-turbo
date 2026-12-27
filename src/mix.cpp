#include "mix.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>

#include "csp_layout.h"
#include "texture.h"
#include "tip_rows.h"

namespace turbo {

MixOriginals g_cspMix{};

namespace {

using namespace rows;
constexpr uint32_t kOne = 0x8000;
constexpr int kChunk = 64;

uint16_t* plane(void* iterator, int offset) { return iterator ? at<uint16_t*>(iterator, offset) : nullptr; }

// Weighted sums of the colours under the dab; CSP derives the colour of the next dab from them.
struct Totals {
    void* raw;
    bool perceptual() const { return at<int>(raw, 0x40) == 1; }
};

inline uint16x8_t narrow(Wide v) { return vcombine_u16(vmovn_u32(v.lo), vmovn_u32(v.hi)); }

// One row of the layer: coverage, colour (three of four channels) and, for some brushes, the stroke mask.
class Row {
public:
    explicit Row(void* self, bool withMask = true)
        : alpha_(plane(at<void*>(self, 0x150), 0x58)), colour_(plane(at<void*>(self, 0x150), 0x60)),
          mask_(withMask ? plane(at<void*>(self, 0x148), 0x58) : nullptr),
          load_(at<uint32_t>(self, 0x258)), brush_{at<uint32_t>(self, 0x254), at<uint32_t>(self, 0x250), at<uint32_t>(self, 0x24c)},
          totals_{at<void*>(self, 0x20)} {}

    // Starts from an earlier state of the layer wherever that has more paint.
    void startFrom(void* self) {
        if (!at<int>(self, 0x2a0)) return;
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
            addUp(vandq_u16(a, visited), c, visited);
            mix(w, visited, a, c);
        }
        vst1q_u16(alphas + x, a);
        vst4q_u16(colours + 4 * x, c);
        if (any && masks) {
            const Wide now = widen(a);
            const Wide m{vshrq_n_u32(vmulq_u32(w.lo, now.lo), 16), vshrq_n_u32(vmulq_u32(w.hi, now.hi), 16)};
            vst1q_u16(masks + x, vmaxq_u16(vld1q_u16(masks + x), narrow(m)));
        }
    }

    inline void addUp(uint16x8_t weight, const uint16x8x4_t& c, uint16x8_t visited) {
        sums_[0] = vpadalq_u32(sums_[0], vpaddlq_u16(weight));
        for (int k = 0; k < 3; ++k) {
            const uint16x8_t v = c.val[2 - k];
            sums_[k + 1] = vpadalq_u32(sums_[k + 1], vmull_u16(vget_low_u16(v), vget_low_u16(weight)));
            sums_[k + 1] = vpadalq_u32(sums_[k + 1], vmull_high_u16(v, weight));
        }
        count_ += vaddvq_u16(vshrq_n_u16(visited, 15));
    }

    // How much of the mixture is what was there before: floor((a << 15) / (a + added)), 0 on an empty pixel.
    // Both numbers are exact as floats; the quotient can only be rounded up to the next whole number.
    static inline uint32x4_t kept(uint32x4_t a, uint32x4_t added) {
        const uint32x4_t top = vshlq_n_u32(a, 15), all = vaddq_u32(a, added);
        const uint32x4_t q = vcvtq_u32_f32(vdivq_f32(vcvtq_f32_u32(top), vcvtq_f32_u32(all)));
        return vaddq_u32(q, vcgtq_u32(vmulq_u32(q, all), top));
    }

    inline void mix(Wide w, uint16x8_t visited, uint16x8_t& a, uint16x8x4_t& c) const {
        const uint32x4_t one = vdupq_n_u32(kOne);
        const Wide before = widen(a), paint{vmulq_n_u32(w.lo, load_), vmulq_n_u32(w.hi, load_)};
        const Wide keep{kept(before.lo, vshrq_n_u32(paint.lo, 15)), kept(before.hi, vshrq_n_u32(paint.hi, 15))};
        const Wide take{vsubq_u32(one, keep.lo), vsubq_u32(one, keep.hi)};
        for (int k = 0; k < 3; ++k) {
            const Wide v = widen(c.val[k]);
            const Wide mixed{vrshrq_n_u32(vmlaq_n_u32(vmulq_u32(keep.lo, v.lo), take.lo, brush_[k]), 15),
                             vrshrq_n_u32(vmlaq_n_u32(vmulq_u32(keep.hi, v.hi), take.hi, brush_[k]), 15)};
            c.val[k] = vbslq_u16(visited, narrow(mixed), c.val[k]);
        }
        const Wide after{vrshrq_n_u32(vmlaq_u32(paint.lo, vsubq_u32(one, w.lo), before.lo), 15),
                         vrshrq_n_u32(vmlaq_u32(paint.hi, vsubq_u32(one, w.hi), before.hi), 15)};
        a = vbslq_u16(visited, narrow(after), a);
    }

    uint16_t *alpha_, *colour_, *mask_;
    const uint16_t *oldAlpha_ = nullptr, *oldColour_ = nullptr, *oldMask_ = nullptr;
    uint32_t load_, brush_[3];
    Totals totals_;
    uint64x2_t sums_[4] = {};
    int count_ = 0;
};

bool mixesPlainly(void* self) { return at<int>(self, csp::inPlotter(0x1f0)) != 1 && !Totals{at<void*>(self, 0x20)}.perceptual(); }

void* textureOf(void* self) { return at<int>(self, 0x1e8) ? at<void*>(self, 0x38) : nullptr; }

template <class Tip>
void paintTip(void* self, int left, int right, int y) {
    const int count = right - left + 1;
    if (count <= 0) return;
    const Tip tip(self);
    const Bitmap selected(self, y);
    void* const texture = textureOf(self);
    Row row(self);
    row.startFrom(self);
    uint32_t coverage[kChunk + kStep], in[kChunk + kStep];
    for (int start = 0; start < count; start += kChunk) {
        const int n = std::min(kChunk, count - start);
        uint32x4_t some = vdupq_n_u32(0);
        for (int i = 0; i < n; i += kStep) {
            const Wide v = tip(start + i);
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

// Strength of a round tip along one row. Large tips are kept with 32 bits per entry.
class RoundCoverage {
public:
    RoundCoverage(void* self, int y, uint32_t strength) : strength_(strength), flat_(!at<int>(self, 0x1d4)), tip_{at<void*>(self, 0x8)} {
        if (flat_) return;
        turned_ = at<int>(self, 0x1d8) != 0;
        const int row = tip_.along(y, 0x40);
        if (turned_) {
            tip_.row() = row;
        } else {
            outside_ = tip_.size() <= absWrap(row);
            if (!outside_) tip_.row() = int(uint32_t(absWrap(row)) << tip_.shift());
        }
        fine_ = at<int>(tip_.raw, 0x20) ? at<const uint32_t*>(tip_.raw, 0x28) : nullptr;
    }
    bool outside() const { return outside_; }
    void read(int x, int count, uint32_t* out) const {
        for (int i = 0; i < count; ++i) out[i] = flat_ ? strength_ : one(x + i);
    }

private:
    uint32_t one(int x) const {
        const uint32_t column = uint32_t(tip_.along(x, 0x38));
        int index;
        if (turned_) {
            const uint32_t row = uint32_t(tip_.row());
            const auto part = [&](long a, long b) { return int(uint32_t(absWrap(int(factor(a) * column + factor(b) * row))) >> 8); };
            const int c = part(0x4c, 0x50), r = part(0x54, 0x58);
            if (c >= tip_.size() || r >= tip_.size()) return 0;
            index = int((uint32_t(r) << tip_.shift()) + uint32_t(c));
        } else {
            const int c = absWrap(int(column));
            if (tip_.size() <= c) return 0;
            index = int(uint32_t(tip_.row()) + uint32_t(c));
        }
        return fine_ ? uint32_t(uint64_t(strength_) * fine_[index] >> 15) : tip_.table()[index] * strength_ >> 15;
    }
    uint32_t factor(long offset) const { return at<uint32_t>(tip_.raw, offset); }

    uint32_t strength_;
    bool flat_, turned_ = false, outside_ = false;
    RoundTip tip_;
    const uint32_t* fine_ = nullptr;
};

}  // namespace

void mixTip(void* self, int left, int right, int y) {
    // Coloured tips and tips stored as tiles are left to CSP.
    if (!mixesPlainly(self) || !at<int>(self, 0x90) || at<int>(self, csp::inPlotter(0x228)) & 0x30) return g_cspMix.tip(self, left, right, y);
    at<int>(self, 0x1d0) ? paintTip<SmoothRow>(self, left, right, y) : paintTip<NearestRow>(self, left, right, y);
}

void mixRound(void* self, int left, int right, int y, int strength) {
    if (!mixesPlainly(self)) return g_cspMix.round(self, left, right, y, strength);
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
    if (!mixesPlainly(self)) return g_cspMix.solid(self, left, right, y, strength);
    if (right < left) return;
    Row row(self, false);
    row.startFrom(self);
    uint32_t coverage[kChunk];
    std::fill_n(coverage, kChunk, uint32_t(strength));
    for (int start = 0, count = right - left + 1; start < count; start += kChunk) row.paint(start, coverage, std::min(kChunk, count - start), true);
    row.finish();
}

}  // namespace turbo
