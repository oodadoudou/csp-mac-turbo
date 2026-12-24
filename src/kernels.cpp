#include "kernels.h"

#include <arm_neon.h>
#include <cstring>

#include "csp_layout.h"
#include "pool.h"

namespace turbo {
namespace {

constexpr uint32_t kOne = 0x8000;  // CSP's fixed-point 1.0
constexpr int kStep = 16;
constexpr int kPixelsPerBand = 16384;

struct Row {
    const uint16_t* mask;
    uint8_t* dstA;
    uint8_t* dstC;
    const uint8_t* bakA;
    const uint8_t* bakC;
};

struct Paint {
    uint32_t opacity;
    uint8x16_t blue, green, red;
};

struct Weights {
    uint16x4_t alpha;   // new destination alpha
    uint32x4_t weight;  // brush colour weight, 0..0x8000
};

// Coverage `a` over backup alpha `A`. The quotient is exact: numerator < 2^23 and divisor < 2^8, so a correctly
// rounded float division can never round up across an integer.
inline Weights weigh(uint32x4_t a, uint32x4_t A) {
    const uint32x4_t one = vdupq_n_u32(kOne);
    const uint32x4_t num = vsubq_u32(vshlq_n_u32(a, 8), a);
    const uint32x4_t den = vshrq_n_u32(vaddq_u32(vmlaq_u32(num, vsubq_u32(one, a), A), vdupq_n_u32(0x4000)), 15);
    const uint32x4_t quo = vcvtq_u32_f32(vdivq_f32(vcvtq_f32_u32(num), vcvtq_f32_u32(den)));
    const uint32x4_t empty = vceqzq_u32(A);
    const uint32x4_t emptyAlpha = vshrq_n_u32(vsubq_u32(a, vdupq_n_u32(1)), 7);
    return {vmovn_u32(vbslq_u32(empty, emptyAlpha, den)), vbslq_u32(empty, one, quo)};
}

// (colour*w + backup*(1-w) + half) >> 15 with a single multiply.
inline uint8x16_t mix(uint8x16_t colour, uint8x16_t backup, const uint32x4_t w[4]) {
    const int16x8_t dLo = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(colour), vget_low_u8(backup)));
    const int16x8_t dHi = vreinterpretq_s16_u16(vsubl_high_u8(colour, backup));
    const uint16x8_t bLo = vmovl_u8(vget_low_u8(backup)), bHi = vmovl_high_u8(backup);
    const auto one = [](uint32x4_t base, int32x4_t diff, uint32x4_t weight) {
        const int32x4_t v = vmlaq_s32(vreinterpretq_s32_u32(base), diff, vreinterpretq_s32_u32(weight));
        return vreinterpretq_u32_s32(vrshrq_n_s32(v, 15));
    };
    const uint32x4_t r0 = one(vshll_n_u16(vget_low_u16(bLo), 15), vmovl_s16(vget_low_s16(dLo)), w[0]);
    const uint32x4_t r1 = one(vshll_high_n_u16(bLo, 15), vmovl_high_s16(dLo), w[1]);
    const uint32x4_t r2 = one(vshll_n_u16(vget_low_u16(bHi), 15), vmovl_s16(vget_low_s16(dHi)), w[2]);
    const uint32x4_t r3 = one(vshll_high_n_u16(bHi, 15), vmovl_high_s16(dHi), w[3]);
    return vuzp1q_u8(vreinterpretq_u8_u16(vuzp1q_u16(vreinterpretq_u16_u32(r0), vreinterpretq_u16_u32(r1))),
                     vreinterpretq_u8_u16(vuzp1q_u16(vreinterpretq_u16_u32(r2), vreinterpretq_u16_u32(r3))));
}

inline void blend16(const Row& r, const Paint& p) {
    const uint16x8_t m0 = vld1q_u16(r.mask), m1 = vld1q_u16(r.mask + 8);
    if (vmaxvq_u16(vorrq_u16(m0, m1)) == 0) return;

    const uint32x4_t cap = vdupq_n_u32(kOne);
    const auto coverage = [&](uint16x4_t m) {
        return vminq_u32(vshrq_n_u32(vmulq_n_u32(vmovl_u16(m), p.opacity), 15), cap);
    };
    const uint32x4_t a[4] = {coverage(vget_low_u16(m0)), coverage(vget_high_u16(m0)), coverage(vget_low_u16(m1)),
                             coverage(vget_high_u16(m1))};
    const uint8x16_t active =
        vuzp1q_u8(vreinterpretq_u8_u16(vuzp1q_u16(vreinterpretq_u16_u32(vtstq_u32(a[0], a[0])),
                                                  vreinterpretq_u16_u32(vtstq_u32(a[1], a[1])))),
                  vreinterpretq_u8_u16(vuzp1q_u16(vreinterpretq_u16_u32(vtstq_u32(a[2], a[2])),
                                                  vreinterpretq_u16_u32(vtstq_u32(a[3], a[3])))));
    if (vmaxvq_u8(active) == 0) return;

    uint8x16x4_t dst = vld4q_u8(r.dstC);
    const uint32x4_t least = vminq_u32(vminq_u32(a[0], a[1]), vminq_u32(a[2], a[3]));
    if (vminvq_u32(least) == kOne) {
        dst.val[0] = p.blue;
        dst.val[1] = p.green;
        dst.val[2] = p.red;
        vst4q_u8(r.dstC, dst);
        vst1q_u8(r.dstA, vdupq_n_u8(255));
        return;
    }

    const uint8x16_t bakA = vld1q_u8(r.bakA);
    const uint16x8_t A0 = vmovl_u8(vget_low_u8(bakA)), A1 = vmovl_high_u8(bakA);
    const Weights k[4] = {weigh(a[0], vmovl_u16(vget_low_u16(A0))), weigh(a[1], vmovl_high_u16(A0)),
                          weigh(a[2], vmovl_u16(vget_low_u16(A1))), weigh(a[3], vmovl_high_u16(A1))};
    const uint32x4_t w[4] = {k[0].weight, k[1].weight, k[2].weight, k[3].weight};
    const uint8x16_t newA = vuzp1q_u8(vreinterpretq_u8_u16(vcombine_u16(k[0].alpha, k[1].alpha)),
                                      vreinterpretq_u8_u16(vcombine_u16(k[2].alpha, k[3].alpha)));

    // CSP leaves a pixel alone when it already shows the brush colour, even if blending would change it.
    const uint8x16_t same =
        vandq_u8(vandq_u8(vceqq_u8(dst.val[0], p.blue), vceqq_u8(dst.val[1], p.green)), vceqq_u8(dst.val[2], p.red));
    const uint8x16_t paint = vbicq_u8(active, same);
    const uint8x16x4_t bak = vld4q_u8(r.bakC);
    dst.val[0] = vbslq_u8(paint, mix(p.blue, bak.val[0], w), dst.val[0]);
    dst.val[1] = vbslq_u8(paint, mix(p.green, bak.val[1], w), dst.val[1]);
    dst.val[2] = vbslq_u8(paint, mix(p.red, bak.val[2], w), dst.val[2]);
    vst4q_u8(r.dstC, dst);
    vst1q_u8(r.dstA, vbslq_u8(active, newA, vld1q_u8(r.dstA)));
}

// The last few pixels go through the same code on a padded copy, so no byte outside the row is touched.
void blendTail(const Row& r, const Paint& p, int n) {
    uint16_t mask[kStep] = {};
    uint8_t dstA[kStep] = {}, dstC[kStep * 4] = {}, bakA[kStep] = {}, bakC[kStep * 4] = {};
    memcpy(mask, r.mask, n * 2);
    memcpy(dstA, r.dstA, n);
    memcpy(dstC, r.dstC, n * 4);
    memcpy(bakA, r.bakA, n);
    memcpy(bakC, r.bakC, n * 4);
    blend16({mask, dstA, dstC, bakA, bakC}, p);
    memcpy(r.dstA, dstA, n);
    memcpy(r.dstC, dstC, n * 4);
}

void composite(void* self, uint64_t lt, uint64_t rb, uint32_t opacity) {
    const csp::Composite c{self};
    const csp::Rect rc = csp::unpack(lt, rb);
    const csp::Block dst = c.dst(), mask = c.mask(), bak = c.backup();
    const csp::Block src = bak && bak.plane0() ? bak : dst;
    const Paint paint{opacity, vdupq_n_u8(uint8_t(c.blue())), vdupq_n_u8(uint8_t(c.green())),
                      vdupq_n_u8(uint8_t(c.red()))};
    const int width = rc.right - rc.left;
    forEachBand(rc.bottom - rc.top, width, kPixelsPerBand, [&](int from, int to) {
        for (long y = from; y < to; ++y) {
            const Row row{reinterpret_cast<const uint16_t*>(mask.plane0() + y * (mask.pitch0() & ~1)),
                          dst.plane0() + y * dst.pitch0(), dst.plane1() + y * dst.pitch1(),
                          src.plane0() + y * src.pitch0(), src.plane1() + y * src.pitch1()};
            int x = 0;
            for (; x + kStep <= width; x += kStep)
                blend16({row.mask + x, row.dstA + x, row.dstC + x * 4, row.bakA + x, row.bakC + x * 4}, paint);
            if (x < width) blendTail({row.mask + x, row.dstA + x, row.dstC + x * 4, row.bakA + x, row.bakC + x * 4}, paint, width - x);
        }
    });
}

}  // namespace

void compositeNormal(void* self, uint64_t lt, uint64_t rb) {
    composite(self, lt, rb, csp::Composite{self}.opacity());
}

void compositeNormalOpaque(void* self, uint64_t lt, uint64_t rb) { composite(self, lt, rb, kOne); }

}  // namespace turbo
