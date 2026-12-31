#pragma once
// One row of any brush tip: plain, grey or coloured, held in one piece or in tiles. Gives coverage and the tip's own colour.
#include <arm_neon.h>
#include <cstdint>

#include "csp_layout.h"
#include "tip_rows.h"
#include "tip_tiles.h"

namespace turbo::rows {

enum class TipKind { plain, grey, coloured };

inline TipKind tipKind(void* self) {
    const int kind = at<int>(self, csp::inPlotter(0x228));
    return kind & 0x20 ? TipKind::coloured : kind & 0x10 ? TipKind::grey : TipKind::plain;
}

// Eight pixels: coverage, and what the tip holds there (blue, green, red or just grey), 0..255.
struct TipStep {
    Wide coverage;
    uint16x8_t value[3];
    uint16x8_t empty;  // set where no sample of the tip has any paint
};

// A pixel of the tip as one number with the coverage in its highest used byte.
template <TipKind Kind>
class FlatTip {
public:
    explicit FlatTip(void* self) : t_(self) {
        // Read for its coverage alone, a tip with colours gives CSP its first byte when smooth, and its alpha otherwise.
        if constexpr (Kind == TipKind::plain)
            if (!at<int>(self, csp::inPlotter(0x1d0))) t_.pixels += tipKind(self) == TipKind::coloured ? 3 : tipKind(self) == TipKind::grey ? 1 : 0;
    }
    uint32x4_t operator()(int32x4_t u, int32x4_t v) const {
        uint32x4_t valid = vdupq_n_u32(~0u);
        const int32x4_t x = vshrq_n_s32(limit(u, t_.maxU, t_.clampU, valid), 15), y = vshrq_n_s32(limit(v, t_.maxV, t_.clampV, valid), 15);
        if (vmaxvq_u32(valid) == 0) return valid;
        int32_t at4[4];
        vst1q_s32(at4, vandq_s32(vmlaq_s32(vmulq_s32(y, t_.strideV), x, t_.strideU), vreinterpretq_s32_u32(valid)));
        return vandq_u32(uint32x4_t{one(at4[0]), one(at4[1]), one(at4[2]), one(at4[3])}, valid);
    }

private:
    uint32_t one(long i) const {
        const uint8_t* p = t_.pixels + i;
        if constexpr (Kind == TipKind::plain) return *p;
        if constexpr (Kind == TipKind::grey) return uint32_t(p[0]) | uint32_t(p[1]) << 8;
        uint32_t v;
        memcpy(&v, p, 4);
        return v;
    }
    ImageTip t_;
};

template <TipKind Kind>
class TiledTip {
public:
    explicit TiledTip(void* self)
        : iterator_(at<void*>(self, 0xb8)), width_(at<int>(self, csp::inPlotter(0x1f8))), height_(at<int>(self, csp::inPlotter(0x1fc))),
          clampX_(at<int>(self, csp::inPlotter(0x22c)) != 0), clampY_(at<int>(self, csp::inPlotter(0x230)) != 0), whole_(csp::locked(iterator_)),
          table_(TipTiles::current()) {
        if (table_ && !table_->of(at<void*>(iterator_, 0x8))) table_ = nullptr;
    }
    uint32x4_t operator()(int32x4_t u, int32x4_t v) const {
        int32_t x[4], y[4];
        vst1q_s32(x, vshrq_n_s32(u, 15)), vst1q_s32(y, vshrq_n_s32(v, 15));
        return {one(x[0], y[0]), one(x[1], y[1]), one(x[2], y[2]), one(x[3], y[3])};
    }

private:
    static int inside(int v, int size) { return v < 0 ? 0 : v >= size ? size - 1 : v; }
    uint32_t one(int x, int y) const {
        if (clampX_) x = inside(x, width_);
        if (clampY_) y = inside(y, height_);
        const csp::Tile& t = tile_.alpha;
        if (!t.rect.contains(x, y)) {
            if (!whole_.contains(x, y)) return 0;
            tile_ = table_ ? table_->at(x, y) : TipTile::find(iterator_, x, y);
        }
        if (!t.pixels) return 0;
        const long dx = x - t.rect.left, dy = y - t.rect.top;
        const uint32_t a = t.pixels[dy * t.pitch + dx * t.step];
        if constexpr (Kind == TipKind::plain) return a;
        const uint8_t* p = tile_.colour + dy * tile_.pitch + dx * tile_.step;
        if constexpr (Kind == TipKind::grey) return uint32_t(p[0]) | a << 8;
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | a << 24;
    }
    void* iterator_;
    int width_, height_;
    bool clampX_, clampY_;
    csp::Rect whole_;
    const TipTiles* table_;
    mutable TipTile tile_{};
};

// Coverage and colour, added up over the samples of a pixel.
template <TipKind Kind, class Store, bool Smooth>
class TipPixels {
public:
    static constexpr TipKind kind = Kind;
    static constexpr bool smooth = Smooth;

    explicit TipPixels(void* self) : self_(self), store_(self), opacity_(at<uint32_t>(self, csp::inPlotter(0x1e4))), top_(line(0x208, 0x210)), bottom_(line(0x218, 0x220)) {}

    TipStep operator()(int i) const {
        const Half a = half(uint32_t(i)), b = half(uint32_t(i) + 4);
        TipStep out;
        out.coverage = {cover(a.alpha), cover(b.alpha)};
        for (int k = 0; k < channels; ++k) out.value[k] = vcombine_u16(vmovn_u32(a.value[k]), vmovn_u32(b.value[k]));
        out.empty = vcombine_u16(vmovn_u32(a.empty), vmovn_u32(b.empty));
        return out;
    }
    Wide coverage(int i) const { return {cover(half(uint32_t(i)).alpha), cover(half(uint32_t(i) + 4).alpha)}; }
    // For brushes that paint one colour: the darker the tip, the more it covers.
    Wide darkness(int i) const {
        if constexpr (Kind == TipKind::plain) return coverage(i);
        const Half a = half(uint32_t(i)), b = half(uint32_t(i) + 4);
        return {dark(a), dark(b)};
    }
    void finish(int count) const {
        NearestRow::store(self_, csp::inPlotter(0x208), top_, count);
        if (Smooth) NearestRow::store(self_, csp::inPlotter(0x218), bottom_, count);
    }

private:
    static constexpr int channels = Kind == TipKind::coloured ? 3 : Kind == TipKind::grey ? 1 : 0;
    struct Half {
        uint32x4_t alpha, value[3], empty;
    };
    struct Added {
        uint32x4_t a = vdupq_n_u32(0), b = a, count = a;  // two 16-bit sums each: even and odd bytes
    };

    Walk line(int p, int d) const {
        const uint32_t steps = Smooth ? 2 : 1;
        return {at<uint32_t>(self_, csp::inPlotter(p)), at<uint32_t>(self_, csp::inPlotter(p + 4)), at<uint32_t>(self_, csp::inPlotter(d)) * steps, at<uint32_t>(self_, csp::inPlotter(d + 4)) * steps};
    }
    uint32x4_t cover(uint32x4_t alpha) const {
        const uint32x4_t v = vmulq_n_u32(alpha, opacity_);
        if constexpr (Smooth) return divide<9>(v);
        else return divide<7>(v);
    }
    uint32x4_t dark(const Half& h) const {
        const uint32x4_t white = vdupq_n_u32(255);
        if constexpr (Kind == TipKind::grey) {
            const uint32x4_t depth = vsubq_u32(white, h.value[0]);
            if constexpr (Smooth) return divide<7>(vmulq_u32(cover(h.alpha), depth));
            const uint32x4_t n = vmulq_u32(vmulq_n_u32(h.alpha, opacity_), depth), k = vdupq_n_u32(0x81018203u);
            return vshrq_n_u32(vuzp2q_u32(vreinterpretq_u32_u64(vmull_u32(vget_low_u32(n), vget_low_u32(k))), vreinterpretq_u32_u64(vmull_high_u32(n, k))), 15);
        }
        constexpr uint32_t kRed = 4936, kGreen = 9687, kBlue = 1891, kWhole = 255 * (kRed + kGreen + kBlue);
        const uint32x4_t depth = vmlsq_n_u32(vmlsq_n_u32(vmlsq_n_u32(vdupq_n_u32(kWhole), h.value[2], kRed), h.value[1], kGreen), h.value[0], kBlue), c = cover(h.alpha);
        const float64x2_t part = vdupq_n_f64((1 + 0x1p-45) / kWhole);  // a touch too much, so that whole numbers stay whole
        const auto share = [&](uint64x2_t n) { return vmovn_u64(vcvtq_u64_f64(vmulq_f64(vcvtq_f64_u64(n), part))); };
        return vcombine_u32(share(vmull_u32(vget_low_u32(c), vget_low_u32(depth))), share(vmull_high_u32(c, depth)));
    }
    void tap(Added& s, int32x4_t u, int32x4_t v) const {
        uint32x4_t p = store_(u, v);
        if constexpr (Kind == TipKind::plain) {
            s.a = vaddq_u32(s.a, p);
            return;
        }
        // Samples without paint do not count towards the colour.
        const uint32x4_t has = vtstq_u32(p, vdupq_n_u32(Kind == TipKind::coloured ? 0xff000000u : 0xff00u));
        p = vandq_u32(p, has);
        s.count = vsubq_u32(s.count, has);
        s.a = vaddq_u32(s.a, vandq_u32(p, vdupq_n_u32(0x00ff00ff)));
        s.b = vaddq_u32(s.b, vandq_u32(vshrq_n_u32(p, 8), vdupq_n_u32(0x00ff00ff)));
    }
    void taps(Added& s, const Walk& w, uint32_t i) const {
        const int32x4_t u = w.us(i), v = w.vs(i);
        tap(s, u, v);
        if constexpr (Smooth) tap(s, vaddq_s32(u, vdupq_n_s32(int(w.du) / 2)), vaddq_s32(v, vdupq_n_s32(int(w.dv) / 2)));
    }
    static uint32x4_t mean(uint32x4_t sum, uint32x4_t count) {
        if constexpr (!Smooth) return sum;
        static constexpr uint32_t kPart[5] = {0, 65536, 32768, 21846, 16384};
        const uint32x4_t part = {kPart[count[0]], kPart[count[1]], kPart[count[2]], kPart[count[3]]};
        return vshrq_n_u32(vmulq_u32(sum, part), 16);
    }
    Half half(uint32_t i) const {
        Added s;
        taps(s, top_, i);
        if constexpr (Smooth) taps(s, bottom_, i);
        const uint32x4_t low = vdupq_n_u32(0xffff);
        Half h;
        if constexpr (Kind == TipKind::plain) h.alpha = s.a, h.empty = vceqzq_u32(s.a);
        if constexpr (Kind == TipKind::grey) h.alpha = s.b, h.value[0] = mean(s.a, s.count), h.empty = vceqzq_u32(s.count);
        if constexpr (Kind == TipKind::coloured) {
            h.alpha = vshrq_n_u32(s.b, 16), h.empty = vceqzq_u32(s.count);
            h.value[0] = mean(vandq_u32(s.a, low), s.count), h.value[1] = mean(vandq_u32(s.b, low), s.count), h.value[2] = mean(vshrq_n_u32(s.a, 16), s.count);
        }
        return h;
    }

    void* self_;
    Store store_;
    uint32_t opacity_;
    Walk top_, bottom_;
};

// Calls work(tip) with the reader that fits this brush.
template <class Work>
void withTip(void* self, Work work) {
    const auto stored = [&]<TipKind Kind, class Store>() { at<int>(self, csp::inPlotter(0x1d0)) ? work(TipPixels<Kind, Store, true>(self)) : work(TipPixels<Kind, Store, false>(self)); };
    const auto kinds = [&]<TipKind Kind>() { at<int>(self, 0x90) ? stored.template operator()<Kind, FlatTip<Kind>>() : stored.template operator()<Kind, TiledTip<Kind>>(); };
    switch (tipKind(self)) {
        case TipKind::plain: return kinds.template operator()<TipKind::plain>();
        case TipKind::grey: return kinds.template operator()<TipKind::grey>();
        case TipKind::coloured: return kinds.template operator()<TipKind::coloured>();
    }
}

// The same for brushes that only need its coverage.
template <class Work>
void withCoverage(void* self, Work work) {
    const auto stored = [&]<class Store>() { at<int>(self, csp::inPlotter(0x1d0)) ? work(TipPixels<TipKind::plain, Store, true>(self)) : work(TipPixels<TipKind::plain, Store, false>(self)); };
    at<int>(self, 0x90) ? stored.template operator()<FlatTip<TipKind::plain>>() : stored.template operator()<TiledTip<TipKind::plain>>();
}

}  // namespace turbo::rows
