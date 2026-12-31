// Smudge and blur brushes: every pixel takes its colour from a moved or blurred copy of the layer.
#include <algorithm>

#include "csp_layout.h"
#include "dressed.h"
#include "pixels.h"
#include "round_rows.h"
#include "smear.h"
#include "tip_pixels.h"

namespace turbo {
namespace {

using namespace rows;

// The copy CSP made for this dab. Outside it, its edge goes on.
class Copy {
public:
    Copy(void* self, int left, int y) {
        void* const copy = at<void*>(self, 0x50);
        void* const picture = at<void*>(copy, 0x18);
        const int side = at<int>(copy, 0x68 - layout::copyCut) - 1;
        const int row = std::min(side, std::max(0, y - at<int>(copy, 0x98 - layout::copyCut)));
        line_ = at<const uint8_t*>(picture, 0x40) + long(at<int>(picture, 0x14)) * row;
        start_ = left - at<int>(copy, 0x94 - layout::copyCut), last_ = side;
    }
    static bool readable(void* self) { return at<int>(at<void*>(at<void*>(self, 0x50), 0x18), 0x28) == 8; }
    uint16x8x4_t read(int i) const {
        const int x = start_ + i;
        const auto* pixels = reinterpret_cast<const uint16_t*>(line_);
        if (x >= 0 && x + kStep - 1 <= last_) return vld4q_u16(pixels + 4 * long(x));
        uint64_t around[kStep];
        for (int k = 0; k < kStep; ++k) around[k] = reinterpret_cast<const uint64_t*>(line_)[std::min(last_, std::max(0, x + k))];
        return vld4q_u16(reinterpret_cast<const uint16_t*>(around));
    }

private:
    const uint8_t* line_;
    int start_, last_;
};

// One row of the layer: coverage, colour and, for some brushes, the stroke mask.
class Layer {
public:
    explicit Layer(void* self) : alpha_(plane(at<void*>(self, 0x150), 0x58)), colour_(plane(at<void*>(self, 0x150), 0x60)), mask_(plane(at<void*>(self, 0x148), 0x58)) {}
    void startFrom(void* self) {
        if (!at<int>(self, csp::inPlotter(0x2a0))) return;
        oldAlpha_ = plane(at<void*>(self, 0x120), 0x58), oldColour_ = plane(at<void*>(self, 0x120), 0x60);
        if (mask_) oldMask_ = plane(at<void*>(self, 0xf0), 0x58);
    }
    bool continues() const { return oldAlpha_ != nullptr; }

    struct Spot {
        uint16x8_t alpha, mask;
        uint16x8x4_t colour;
    };
    Spot read(int i, int n) const {
        Spot s{ones(alpha_ + i, n), mask_ ? ones(mask_ + i, n) : vdupq_n_u16(0), fours(colour_ + 4 * i, n)};
        if (!oldAlpha_) return s;
        const uint16x8_t before = ones(oldAlpha_ + i, n), more = vcltq_u16(s.alpha, before);
        const uint16x8x4_t was = fours(oldColour_ + 4 * i, n);
        s.alpha = vmaxq_u16(s.alpha, before);
        for (int k = 0; k < 3; ++k) s.colour.val[k] = vbslq_u16(more, was.val[k], s.colour.val[k]);
        if (oldMask_) s.mask = vmaxq_u16(s.mask, ones(oldMask_ + i, n));
        return s;
    }
    void write(int i, int n, const Spot& s) const {
        putOnes(alpha_ + i, n, s.alpha);
        if (mask_) putOnes(mask_ + i, n, s.mask);
        putFours(colour_ + 4 * i, n, s.colour);
    }

private:
    uint16_t *alpha_, *colour_, *mask_;
    const uint16_t *oldAlpha_ = nullptr, *oldColour_ = nullptr, *oldMask_ = nullptr;
};

// Lays the copy, with some of the brush's own colour, over the layer.
class Smudge {
public:
    Smudge(void* self, bool tip)
        : tip_(tip), mixer_(mixesPerceptually(self) ? Mixer::perceptual(linearity(self)) : Mixer()), load_(at<uint32_t>(self, csp::inPlotter(0x258))), own_(at<uint32_t>(self, csp::inPlotter(0x27c))),
          thicken_(at<uint32_t>(self, csp::inPlotter(0x280))), brush_(evenly(at<uint32_t>(self, csp::inPlotter(0x24c)), at<uint32_t>(self, csp::inPlotter(0x250)), at<uint32_t>(self, csp::inPlotter(0x254)))) {}

    void paint(Layer::Spot& s, Wide w, uint16x8_t visited, const uint16x8x4_t& copy) const {
        const uint16x8_t none = vceqzq_u16(copy.val[3]);
        const Wide thickness = widen(copy.val[3]);
        Colours c = coloursOf(copy);
        const bool adds = load_ && own_;
        if (adds && own_ >> 15) c = brush_;
        else if (adds) c = choose(tip_ || thicken_ ? none : vdupq_n_u16(0), brush_, tinted(c));
        else if (!tip_ && thicken_) c = choose(none, brush_, c);
        const auto thick = [&](uint32x4_t v) { return vshrq_n_u32(vmlaq_n_u32(vdupq_n_u32(load_ * thicken_), v, kOne - thicken_), 15); };
        Wide a{thick(thickness.lo), thick(thickness.hi)};
        if (tip_ && !adds) a = choose(none, even(0), a);

        const Wide was = widen(s.alpha);
        const uint32x4_t one = vdupq_n_u32(kOne);
        const auto kept = [&](uint32x4_t v, uint32x4_t cover) { return vbicq_u32(quotient(vshlq_n_u32(v, 15), vsraq_n_u32(v, vmulq_n_u32(cover, load_), 15)), vceqzq_u32(v)); };
        const Wide keep{kept(was.lo, w.lo), kept(was.hi, w.hi)}, take{vsubq_u32(one, keep.lo), vsubq_u32(one, keep.hi)};
        const Colours mixed = mixer_(keep, coloursOf(s.colour), take, c);
        for (int k = 0; k < 3; ++k) s.colour.val[k] = vbslq_u16(visited, narrow(mixed.c[2 - k]), s.colour.val[k]);
        const auto over = [&](uint32x4_t v, uint32x4_t t, uint32x4_t cover) { return vrshrq_n_u32(vmlaq_u32(vmulq_u32(vsubq_u32(one, cover), v), t, cover), 15); };
        s.alpha = vbslq_u16(visited, narrow({over(was.lo, a.lo, w.lo), over(was.hi, a.hi, w.hi)}), s.alpha);
        const Wide now = widen(vandq_u16(s.alpha, visited));
        s.mask = vmaxq_u16(s.mask, narrow({vshrq_n_u32(vmulq_u32(w.lo, now.lo), 16), vshrq_n_u32(vmulq_u32(w.hi, now.hi), 16)}));
    }

private:
    Colours tinted(const Colours& c) const {
        if (mixer_) return mixer_(even(kOne - own_), c, even(own_), brush_);
        Colours out;
        for (int k = 0; k < 3; ++k) {
            const auto part = [&](uint32x4_t v, uint32x4_t b) { return vshrq_n_u32(vmlaq_n_u32(vmulq_n_u32(v, kOne - own_), b, own_), 15); };
            out.c[k] = {part(c.c[k].lo, brush_.c[k].lo), part(c.c[k].hi, brush_.c[k].hi)};
        }
        return out;
    }
    bool tip_;
    Mixer mixer_;
    uint32_t load_, own_, thicken_;
    Colours brush_;
};

bool ready(void* self) { return (!mixesPerceptually(self) || curveTables()) && Copy::readable(self); }

void paintStretch(const Layer& layer, const Smudge& smudge, const Copy& copy, int start, int size, const uint32_t* coverage) {
    for (int i = 0; i < size; i += kStep) {
        const int n = std::min(kStep, size - i);
        const Wide w = load(coverage + i);
        const uint16x8_t visited = some(w);
        const bool any = vmaxvq_u16(visited) != 0;
        if (!any && !layer.continues()) continue;
        Layer::Spot s = layer.read(start + i, n);
        if (any) smudge.paint(s, w, visited, copy.read(start + i));
        layer.write(start + i, n, s);
    }
}

}  // namespace

void blurRound(void* self, int left, int right, int y, int strength) {
    if (!ready(self)) return g_cspSmear.blurRound(self, left, right, y, strength);
    const RoundCoverage tip(self, y, uint32_t(strength), true);
    if (right < left) return;
    const Dress dress(self, left, y);
    const Layer layer(self);
    const Smudge smudge(self, false);
    const Copy copy(self, left, y);
    const int count = right - left + 1;
    for (int start = 0; start < count; start += kChunk) {
        const int size = std::min(kChunk, count - start);
        uint32_t coverage[kChunk] = {};
        tip.read(left + start, size, coverage);
        dress.select(start, size, coverage);
        dress.texture(start, size, coverage);
        paintStretch(layer, smudge, copy, start, size, coverage);
    }
}

void blurTip(void* self, int left, int right, int y) {
    if (!ready(self)) return g_cspSmear.blurTip(self, left, right, y);
    if (right < left) return;
    withCoverage(self, [&](const auto& tip) {
        const Dress dress(self, left, y);
        Layer layer(self);
        layer.startFrom(self);
        const Smudge smudge(self, true);
        const Copy copy(self, left, y);
        const int count = right - left + 1;
        for (int start = 0; start < count; start += kChunk) {
            const int size = std::min(kChunk, count - start);
            uint32_t coverage[kChunk] = {}, inside[kChunk];
            for (int i = 0; i < size; i += kStep) store(coverage + i, tip.coverage(start + i));
            std::fill(coverage + size, coverage + kChunk, 0u);
            memcpy(inside, coverage, sizeof inside);
            dress.select(start, size, coverage);
            dress.texture(start, size, coverage);
            for (int i = 0; i < size; ++i) coverage[i] = inside[i] ? coverage[i] : 0;
            paintStretch(layer, smudge, copy, start, size, coverage);
        }
        tip.finish(count);
    });
}

}  // namespace turbo
