#pragma once
// Coverage of a row after the selection and the paper texture.
#include <cstdint>

#include "pixels.h"
#include "texture.h"

namespace turbo::rows {

class Dress {
public:
    Dress(void* self, int left, int y) : selected_(self, y), texture_(textureOf(self)), left_(left), y_(y) {}
    bool textured() const { return texture_ != nullptr; }
    bool plain() const { return !texture_ && !selected_.line; }

    // Where nothing is selected.
    void select(int start, int n, uint32_t* coverage) const {
        if (selected_.line)
            for (int i = 0; i < n; ++i) coverage[i] = selected_.has(left_ + start + i) ? coverage[i] : 0;
    }
    // The texture can put paint where there was none; `onlyInside` leaves pixels alone that `inside` has no paint for.
    void texture(int start, int n, uint32_t* coverage) const {
        if (!texture_) return;
        uint32_t out[kChunk];
        textureRow(texture_, left_ + start, y_, n, coverage, out);
        memcpy(coverage, out, size_t(n) * 4);
    }

private:
    Bitmap selected_;
    void* texture_;
    int left_, y_;
};

inline Wide load(const uint32_t* v) { return {vld1q_u32(v), vld1q_u32(v + 4)}; }
inline void store(uint32_t* to, Wide v) { vst1q_u32(to, v.lo), vst1q_u32(to + 4, v.hi); }

}  // namespace turbo::rows
