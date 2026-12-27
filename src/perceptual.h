#pragma once
// CSP's perceptual mixing (混色模式：知覺): colours go through a curve, a matrix and a second curve, are mixed there and go back.
#include <arm_neon.h>
#include <cstdint>

#include "csp_layout.h"
#include "tip_rows.h"

namespace turbo::rows {

// One direction of the way. Colours are three channels of eight pixels in the order the layer lists them from the end.
class ColourCurve {
public:
    ColourCurve() = default;
    static ColourCurve to(void* tables, int linearity) { return {at<const uint16_t* const*>(tables, 0x180)[linearity], &at<int32_t>(tables, 0), at<const uint16_t*>(tables, 0x160)}; }
    static ColourCurve back(void* tables, int linearity) { return {at<const uint16_t*>(tables, 0x168), &at<int32_t>(tables, 0x24), at<const uint16_t* const*>(tables, 0x198)[linearity]}; }

    explicit operator bool() const { return first_ != nullptr; }

    void apply(const Wide in[3], Wide out[3]) const {
        uint32x4_t lo[3], hi[3];
        for (int k = 0; k < 3; ++k) lo[k] = look(first_, vrshrq_n_u32(in[k].lo, 1)), hi[k] = look(first_, vrshrq_n_u32(in[k].hi, 1));
        for (int k = 0; k < 3; ++k) out[k] = {stretch(look(second_, row(lo, k))), stretch(look(second_, row(hi, k)))};
    }

private:
    ColourCurve(const uint16_t* first, const int32_t* matrix, const uint16_t* second) : first_(first), matrix_(matrix), second_(second) {}

    static inline uint32x4_t look(const uint16_t* table, uint32x4_t index) {
        const uint64_t a = vgetq_lane_u64(vreinterpretq_u64_u32(index), 0), b = vgetq_lane_u64(vreinterpretq_u64_u32(index), 1);
        uint16x4_t v = vld1_dup_u16(table + uint32_t(a));
        v = vld1_lane_u16(table + (a >> 32), v, 1);
        v = vld1_lane_u16(table + uint32_t(b), v, 2);
        return vmovl_u16(vld1_lane_u16(table + (b >> 32), v, 3));
    }
    // Rounded to 15 fractional bits and kept within 0..1.
    inline uint32x4_t row(const uint32x4_t v[3], int k) const {
        const int32x4_t a = vreinterpretq_s32_u32(v[0]), b = vreinterpretq_s32_u32(v[1]), c = vreinterpretq_s32_u32(v[2]);
        const int32_t ma = matrix_[k], mb = matrix_[3 + k], mc = matrix_[6 + k];
        const int64x2_t lo = vmlal_n_s32(vmlal_n_s32(vmull_n_s32(vget_low_s32(a), ma), vget_low_s32(b), mb), vget_low_s32(c), mc);
        const int64x2_t hi = vmlal_high_n_s32(vmlal_high_n_s32(vmull_high_n_s32(a, ma), b, mb), c, mc);
        const int32x4_t sum = vqrshrn_high_n_s64(vqrshrn_n_s64(lo, 15), hi, 15);
        return vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(sum, vdupq_n_s32(0)), vdupq_n_s32(0x8000)));
    }
    static inline uint32x4_t stretch(uint32x4_t v) { return vrshrq_n_u32(vsubq_u32(vshlq_n_u32(v, 16), v), 15); }

    const uint16_t* first_ = nullptr;
    const int32_t* matrix_ = nullptr;
    const uint16_t* second_ = nullptr;
};

}  // namespace turbo::rows
