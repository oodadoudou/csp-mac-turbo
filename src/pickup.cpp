#include "pickup.h"

#include <algorithm>
#include <atomic>

#include "csp_layout.h"
#include "pixels.h"
#include "pool.h"

namespace turbo {

PickupOriginals g_cspPickup{};

namespace {

using namespace rows;

constexpr int kPixelsPerBand = 40000;  // about 50 µs of copying

// Where CSP keeps what a row needs; x and y count from the corner of the picture.
struct MixJob {
    const uint16_t* carried;
    uint16_t* picked;
    int pitch, left, right, top;
    csp::Rect inside;  // what the last dab covered; there is nothing to mix outside
    uint32_t ofCarried, ofPicked;
    int perceptual, linearity, copyOutside;
};

void mixStretch(const MixJob& job, const Mixer& mixer, const uint16_t* carried, uint16_t* picked, int count) {
    for (int i = 0; i < count; i += kStep) {
        const int n = std::min(kStep, count - i);
        const uint16x8x4_t from = fours(carried + 4 * i, n);
        uint16x8x4_t to = fours(picked + 4 * i, n);
        const Wide a = widen(from.val[3]), b = widen(to.val[3]);
        const Wide part{vmulq_n_u32(a.lo, job.ofCarried), vmulq_n_u32(a.hi, job.ofCarried)};
        const Wide alpha{vshrq_n_u32(vmlaq_n_u32(part.lo, b.lo, job.ofPicked), 15), vshrq_n_u32(vmlaq_n_u32(part.hi, b.hi, job.ofPicked), 15)};
        const auto share = [](uint32x4_t p, uint32x4_t of) { return vbicq_u32(quotient(p, of), vceqzq_u32(of)); };
        const Wide take{share(part.lo, alpha.lo), share(part.hi, alpha.hi)};
        const uint32x4_t one = vdupq_n_u32(kOne);
        const Wide keep{vsubq_u32(one, take.lo), vsubq_u32(one, take.hi)};
        const Colours x = coloursOf(from), y = coloursOf(to);
        Colours mixed;
        if (mixer) {
            mixed = mixer(take, x, keep, y);
        } else {
            for (int k = 0; k < 3; ++k)
                mixed.c[k] = {vshrq_n_u32(vmlaq_u32(vmulq_u32(take.lo, x.c[k].lo), keep.lo, y.c[k].lo), 15), vshrq_n_u32(vmlaq_u32(vmulq_u32(take.hi, x.c[k].hi), keep.hi, y.c[k].hi), 15)};
        }
        const uint16x8_t nothing = vceqzq_u16(from.val[3]), empty = vceqzq_u16(to.val[3]);
        for (int k = 0; k < 3; ++k) to.val[k] = vbslq_u16(nothing, to.val[k], vbslq_u16(empty, from.val[k], narrow(mixed.c[2 - k])));
        to.val[3] = narrow(alpha);
        putFours(picked + 4 * i, n, to);
    }
}

}  // namespace

int pickupCopy(void* picture, int x, int y, int width, int height, void* surface, int fromX, int fromY) {
    if (width <= 0 || height <= 0) return g_cspPickup.copy(picture, x, y, width, height, surface, fromX, fromY);
    std::atomic<int> all{1};
    forEachBand(height, width, kPixelsPerBand, [&](int first, int end) {
        if (!g_cspPickup.copy(picture, x, y + first, width, end - first, surface, fromX, fromY + first)) all = 0;
    });
    return all;
}

void pickupMix(void* const* raw, int row) {
    const MixJob& job = *static_cast<const MixJob*>(*raw);
    const long start = long(job.pitch) * row;
    const uint16_t* carried = job.carried + start;
    uint16_t* picked = job.picked + start;
    const int y = job.top + row;
    const bool crosses = y >= job.inside.top && y < job.inside.bottom && job.inside.left < job.inside.right;
    const int from = crosses ? std::clamp(job.inside.left, job.left, std::max(job.left, job.right)) : job.right, to = crosses ? std::clamp(job.inside.right, from, std::max(from, job.right)) : job.right;
    const auto outside = [&](int a, int b) {
        if (job.copyOutside && a < b) memcpy(picked + 4 * long(a), carried + 4 * long(a), size_t(b - a) * 8);
    };
    outside(job.left, from);
    if (from < to) mixStretch(job, job.perceptual == 1 ? Mixer::perceptual(job.linearity) : Mixer(), carried + 4 * long(from), picked + 4 * long(from), to - from);
    outside(to, job.right);
}

}  // namespace turbo
