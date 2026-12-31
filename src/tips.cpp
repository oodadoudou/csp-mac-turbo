#include "tips.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>

#include "csp_layout.h"
#include "round_rows.h"
#include "texture.h"
#include "tip_pixels.h"
#include "tip_rows.h"

namespace turbo {

namespace {

using namespace rows;
// Destination state shared by every tip loop: a 16-bit coverage row that only ever grows towards `cap`.
struct Stroke {
    uint16_t* dst;
    const uint16_t* floor;  // earlier coverage to start from, or null
    uint32_t cap;
    bool replace;  // take the maximum instead of accumulating

    explicit Stroke(void* self)
        : dst(at<uint16_t*>(at<void*>(self, 0x148), 0x58)),
          floor(at<uint32_t>(self, csp::inPlotter(0x2a0)) ? at<const uint16_t*>(at<void*>(self, 0xf0), 0x58) : nullptr),
          cap(at<uint32_t>(self, csp::inPlotter(0x1e0))),
          replace(at<uint32_t>(self, csp::inPlotter(0x1dc)) != 0) {}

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

// `row(i)` gives eight pixels; without `spreads` the texture leaves pixels outside the tip alone.
template <class Row>
void dressed(void* self, int left, int count, int y, const Row& row, bool spreads) {
    const Bitmap selected(self, y);
    void* texture = at<int>(self, csp::inPlotter(0x1e8)) ? at<void*>(self, 0x38) : nullptr;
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
            for (int i = 0; i < n; ++i) coverage[i] = coverage[i] || (spreads && (!selected.line || selected.has(left + start + i))) ? textured[i] : 0;
        }
        Stroke s = whole;
        s.dst += start;
        if (s.floor) s.floor += start;
        sweep(s, n, [&](int i) { return Wide{vld1q_u32(coverage + i), vld1q_u32(coverage + i + 4)}; });
    }
}

template <class Row>
void imageTipFull(void* self, int left, int right, int y) {
    const int count = right - left + 1;
    if (count <= 0) return;
    if (at<int>(self, 0x90) && tipKind(self) == TipKind::plain) {
        const Row row(self);
        dressed(self, left, count, y, row, false);
        return row.finish(count);
    }
    withTip(self, [&](const auto& tip) {
        dressed(self, left, count, y, [&](int i) { return tip.darkness(i); }, false);
        tip.finish(count);
    });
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

void tipRoundFull(void* self, int left, int right, int y, unsigned opacity) {
    const RoundCoverage tip(self, y, opacity);
    if (tip.outside() || right < left) return;
    dressed(self, left, right - left + 1, y, [&](int i) {
        uint32_t v[kStep];
        tip.read(left + i, kStep, v);
        return Wide{vld1q_u32(v), vld1q_u32(v + 4)};
    }, true);
}

void tipImageNearest(void* self, int left, int right) { imageTip<NearestRow>(self, left, right); }
void tipImageSmooth(void* self, int left, int right) { imageTip<SmoothRow>(self, left, right); }

void tipImageNearestFull(void* self, int left, int right, int y) { imageTipFull<NearestRow>(self, left, right, y); }
void tipImageSmoothFull(void* self, int left, int right, int y) { imageTipFull<SmoothRow>(self, left, right, y); }

}  // namespace turbo
