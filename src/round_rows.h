#pragma once
#include <cstdint>

#include "tip_rows.h"

namespace turbo::rows {

// Strength of a round tip along one row. Large tips are kept with 32 bits per entry.
class RoundCoverage {
public:
    // `placed`: CSP has already looked up the row of the tip.
    RoundCoverage(void* self, int y, uint32_t strength, bool placed = false) : strength_(strength), flat_(!at<int>(self, csp::inPlotter(0x1d4))), tip_{at<void*>(self, 0x8)} {
        if (flat_) return;
        turned_ = at<int>(self, csp::inPlotter(0x1d8)) != 0;
        fine_ = at<int>(tip_.raw, 0x20) ? at<const uint32_t*>(tip_.raw, 0x28) : nullptr;
        if (placed) return;
        const int row = tip_.along(y, 0x40);
        if (turned_) {
            tip_.row() = row;
        } else {
            outside_ = tip_.size() <= absWrap(row);
            if (!outside_) tip_.row() = int(uint32_t(absWrap(row)) << tip_.shift());
        }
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

}  // namespace turbo::rows
