#include "blur.h"

#include <algorithm>

#include "pixels.h"
#include "pool.h"

namespace turbo {

BlurAcrossFn g_cspBlurAcross = nullptr;
BlurDownFn g_cspBlurDown = nullptr;
BlurPlainFn g_cspBlurPlainAcross = nullptr, g_cspBlurPlainDown = nullptr;

namespace {

using namespace rows;

constexpr int kStrip = 64;  // columns that go down together
constexpr int kPixelsPerBand = 20000;
constexpr uint64_t kFull = (layout::copyCut ? 1 : 255) * 65535;  // a pixel that counts completely
constexpr uint16_t kNoColour = 0xffff;   // CSP's colour where there is nothing

// A plain picture in memory, as opposed to a tiled surface.
struct Picture {
    void* raw;
    bool has(int bytesPerPixel) const { return raw && at<void*>(raw, 0x40) && step() == bytesPerPixel; }
    int step() const { return at<int>(raw, 0x28); }
    int pitch() const { return at<int>(raw, 0x14); }
    bool contains(const csp::Rect& r) const { return r.left >= 0 && r.top >= 0 && r.right <= at<int>(raw, 0x8) && r.bottom <= at<int>(raw, 0xc); }
    template <class T>
    T* pixel(int x, int y) const { return reinterpret_cast<T*>(at<char*>(raw, 0x40) + long(y) * pitch() + long(x) * step()); }
};

struct Job {
    void* raw;
    Picture original() const { return {at<void*>(raw, 0x8)}; }
    // How much each pixel counts. 4.1 has neither: there every pixel counts once.
    Picture mask() const { return {layout::copyCut ? nullptr : at<void*>(raw, 0x48)}; }
    Picture weights() const { return {layout::copyCut ? nullptr : at<void*>(raw, 0x58)}; }
    csp::Rect area() const { return at<csp::Rect>(raw, 0x74 - layout::copyCut); }
    csp::Rect inside() const { return at<csp::Rect>(raw, 0x84 - layout::copyCut); }  // what the last dab covered
    bool perceptual() const { return at<int>(raw, 0xa4 - layout::copyCut) == 1; }
    int linearity() const { return at<int>(raw, 0xa8 - layout::copyCut); }

    bool replaceable(Picture from, Picture to, bool converts) const {
        const csp::Rect r = area();
        for (const Picture p : {from, to, original()}) if (!p.has(8) || !p.contains(r)) return false;
        if (from.pitch() != to.pitch() || original().pitch() != to.pitch() || (converts && !curveTables())) return false;
        return layout::copyCut || (mask().has(1) && mask().contains(r) && weights().has(2) && weights().contains(r));
    }
};

// What eight windows add up to.
struct alignas(16) Sums {
    uint64_t alpha[kStep], colour[3][kStep];
    uint32_t weight[kStep];
};

// Eight pixels; the colours are in the order of the picture.
struct Pixels {
    uint16x8_t colour[3], alpha;
};

// Quotients of 0..0xffff as doubles. They may be off by a hair, which matters only next to a whole number: `closest` keeps
// the smallest distance above one, and when that is no more than the hair the caller divides again, exactly.
constexpr double kHair = 0x1p-30;

inline uint64x2_t divided(uint64x2_t n, float64x2_t over, float64x2_t& closest) {
    const float64x2_t q = vfmaq_f64(vdupq_n_f64(kHair), vcvtq_f64_u64(n), over), whole = vrndq_f64(q);
    closest = vminnmq_f64(closest, vsubq_f64(q, whole));
    return vcvtq_u64_f64(whole);
}

inline uint64x2_t dividedExactly(uint64x2_t n, uint64x2_t d) {
    const auto one = [](uint64_t a, uint64_t b) { return b ? a / b : 0; };
    return {one(vgetq_lane_u64(n, 0), vgetq_lane_u64(d, 0)), one(vgetq_lane_u64(n, 1), vgetq_lane_u64(d, 1))};
}

inline uint16x8_t together(const uint64x2_t v[4]) {
    return vcombine_u16(vmovn_u32(vcombine_u32(vmovn_u64(v[0]), vmovn_u64(v[1]))), vmovn_u32(vcombine_u32(vmovn_u64(v[2]), vmovn_u64(v[3]))));
}

template <bool kExact>
inline Pixels averageOf(const Sums& s, uint64x2_t full, float64x2_t& closest) {
    uint64x2_t alpha[4], colour[3][4];
    const float64x2_t one = vdupq_n_f64(1);
    for (int i = 0; i < 4; ++i) {
        const uint64x2_t sum = vld1q_u64(s.alpha + 2 * i), weight = vmovl_u32(vld1_u32(s.weight + 2 * i));
        const uint64x2_t none = vceqzq_u64(sum);
        const float64x2_t sums = vcvtq_f64_u64(sum), over = vdivq_f64(one, sums), overWeight = vdivq_f64(one, vcvtq_f64_u64(weight));
        const auto mean = [&](uint64x2_t of, uint64x2_t by, float64x2_t inverse) {
            const uint64x2_t n = vsraq_n_u64(of, by, 1);
            return kExact ? dividedExactly(n, by) : divided(n, inverse, closest);
        };
        alpha[i] = vbicq_u64(vbslq_u64(vcgeq_u64(sum, full), vdupq_n_u64(0xffff), mean(sum, weight, overWeight)), none);
        for (int k = 0; k < 3; ++k) colour[k][i] = vorrq_u64(mean(vld1q_u64(s.colour[k] + 2 * i), sum, over), none);  // kNoColour
    }
    return {{together(colour[0]), together(colour[1]), together(colour[2])}, together(alpha)};
}

inline Pixels average(const Sums& s, uint64x2_t full) {
    float64x2_t closest = vdupq_n_f64(1);
    const Pixels p = averageOf<false>(s, full, closest);
    return vminvq_f64(closest) > 2 * kHair ? p : averageOf<true>(s, full, closest);
}

inline void convert(const ColourCurve& curve, const uint16x8_t in[3], uint16x8_t out[3]) {
    const Wide from[3] = {widen(in[2]), widen(in[1]), widen(in[0])};
    Wide to[3];
    curve.apply(from, to);
    for (int k = 0; k < 3; ++k) out[2 - k] = narrow(to[k]);
}

// ---- along the rows

struct Across {
    csp::Rect area;
    Picture from, to, mask, weights;
    int radius;
    ColourCurve curve;

    void row(int y) const {
        uint16_t* const source = from.pixel<uint16_t>(0, y);
        if (curve) {
            for (int x = area.left; x < area.right; x += kStep) {
                const int n = std::min(kStep, area.right - x);
                uint16x8x4_t p = fours(source + 4 * x, n);
                uint16x8_t c[3];
                convert(curve, p.val, c);
                for (int k = 0; k < 3; ++k) p.val[k] = vbslq_u16(vceqzq_u16(p.val[3]), p.val[k], c[k]);
                putFours(source + 4 * x, n, p);
            }
        }
        slide(source, mask.raw ? mask.pixel<uint8_t>(0, y) : nullptr, to.pixel<uint16_t>(0, y), weights.raw ? weights.pixel<uint16_t>(0, y) : nullptr);
    }

    void slide(const uint16_t* source, const uint8_t* strength, uint16_t* out, uint16_t* outWeight) const {
        const uint32_t size = 2 * uint32_t(radius) + 1;
        const uint64x2_t full = vdupq_n_u64(size * kFull);
        const uint64_t over = (1ull << 40) / size + 1;  // exact for everything that `size` bytes add up to
        uint64_t alpha = 0, colour[3] = {};
        uint32_t weight = 0;
        const auto counts = [&](int x) { return uint64_t(layout::copyCut ? 1 : strength[x]); };
        const auto add = [&](int x) {
            const uint16_t* p = source + 4 * long(x);
            const uint64_t w = counts(x), part = w * p[3];
            weight += uint32_t(w), alpha += part;
            for (int k = 0; k < 3; ++k) colour[k] += part * p[k];
        };
        const auto remove = [&](int x) {
            const uint16_t* p = source + 4 * long(x);
            const uint64_t w = counts(x), part = w * p[3];
            weight -= uint32_t(w), alpha -= part;
            for (int k = 0; k < 3; ++k) colour[k] -= part * p[k];
        };
        for (int x = area.left; x < std::min(area.left + radius, area.right); ++x) add(x);
        Sums sums{};
        for (int x = area.left; x < area.right; x += kStep) {
            const int n = std::min(kStep, area.right - x);
            uint16_t means[kStep];
            for (int i = 0; i < n; ++i) {
                if (x + i > area.left + radius) remove(x + i - radius - 1);
                if (x + i + radius < area.right) add(x + i + radius);
                sums.alpha[i] = alpha, sums.weight[i] = weight;
                for (int k = 0; k < 3; ++k) sums.colour[k][i] = colour[k];
                means[i] = uint16_t((weight + uint32_t(radius)) * over >> 40);
            }
            const Pixels p = average(sums, full);
            putFours(out + 4 * long(x), n, {{p.colour[0], p.colour[1], p.colour[2], p.alpha}});
            if (outWeight) memcpy(outWeight + x, means, size_t(n) * 2);
        }
    }
};

// ---- down the columns

template <bool kAdd>
inline void count(Sums& s, const uint16x8x4_t& p, uint16x8_t weight) {
    const uint32x4_t part[2] = {vmull_u16(vget_low_u16(p.val[3]), vget_low_u16(weight)), vmull_high_u16(p.val[3], weight)};
    const uint32x4_t w[2] = {vld1q_u32(s.weight), vld1q_u32(s.weight + 4)};
    vst1q_u32(s.weight, kAdd ? vaddw_u16(w[0], vget_low_u16(weight)) : vsubw_u16(w[0], vget_low_u16(weight)));
    vst1q_u32(s.weight + 4, kAdd ? vaddw_high_u16(w[1], weight) : vsubw_high_u16(w[1], weight));
    for (int h = 0; h < 2; ++h) {
        const uint64x2_t a = vld1q_u64(s.alpha + 4 * h), b = vld1q_u64(s.alpha + 4 * h + 2);
        vst1q_u64(s.alpha + 4 * h, kAdd ? vaddw_u32(a, vget_low_u32(part[h])) : vsubw_u32(a, vget_low_u32(part[h])));
        vst1q_u64(s.alpha + 4 * h + 2, kAdd ? vaddw_high_u32(b, part[h]) : vsubw_high_u32(b, part[h]));
    }
    for (int k = 0; k < 3; ++k) {
        const Wide c = widen(p.val[k]);
        const uint32x4_t of[2] = {c.lo, c.hi};
        for (int h = 0; h < 2; ++h) {
            uint64_t* to = s.colour[k] + 4 * h;
            const uint64x2_t a = vld1q_u64(to), b = vld1q_u64(to + 2);
            vst1q_u64(to, kAdd ? vmlal_u32(a, vget_low_u32(part[h]), vget_low_u32(of[h])) : vmlsl_u32(a, vget_low_u32(part[h]), vget_low_u32(of[h])));
            vst1q_u64(to + 2, kAdd ? vmlal_high_u32(b, part[h], of[h]) : vmlsl_high_u32(b, part[h], of[h]));
        }
    }
}

// floor(n / d) for quotients up to 0x10000 and any d but 0.
inline uint32x4_t smallQuotient(uint32x4_t n, uint32x4_t d) {
    const uint64x2_t lo = vcvtq_u64_f64(vdivq_f64(vcvtq_f64_u64(vmovl_u32(vget_low_u32(n))), vcvtq_f64_u64(vmovl_u32(vget_low_u32(d)))));
    const uint64x2_t hi = vcvtq_u64_f64(vdivq_f64(vcvtq_f64_u64(vmovl_high_u32(n)), vcvtq_f64_u64(vmovl_high_u32(d))));
    return vcombine_u32(vmovn_u64(lo), vmovn_u64(hi));
}

struct Down {
    csp::Rect area, inside;
    Picture from, to, original, mask, weights;
    int radius;
    uint32_t keep;  // of what is there already, inside
    bool outside, masked;
    ColourCurve there, back;

    void columns(int first, int end) const {
        const int groups = (end - first + kStep - 1) / kStep, height = area.bottom - area.top;
        const uint64x2_t full = vdupq_n_u64((2 * uint64_t(radius) + 1) * kFull);
        Sums sums[kStrip / kStep] = {};
        const auto width = [&](int g) { return std::min(kStep, end - first - g * kStep); };
        const auto pixels = [&](int g, int y) { return fours(from.pixel<uint16_t>(first + g * kStep, area.top + y), width(g)); };
        const auto weight = [&](int g, int y) { return layout::copyCut ? vdupq_n_u16(1) : ones(weights.pixel<uint16_t>(first + g * kStep, area.top + y), width(g)); };
        for (int y = 0; y < std::min(radius, height); ++y)
            for (int g = 0; g < groups; ++g) count<true>(sums[g], pixels(g, y), weight(g, y));
        for (int y = 0; y < height; ++y)
            for (int g = 0; g < groups; ++g) {
                if (y > radius) count<false>(sums[g], pixels(g, y - radius - 1), weight(g, y - radius - 1));
                if (y + radius < height) count<true>(sums[g], pixels(g, y + radius), weight(g, y + radius));
                finish(average(sums[g], full), first + g * kStep, area.top + y, width(g));
            }
    }

    // Where the brush tip is thin, the picture stays sharp.
    void sharpen(Pixels& p, int x, int y, int n) const {
        const uint16x8_t m = ones(mask.pixel<uint8_t>(x, y), n);
        if (n == kStep && vminvq_u16(m) == 255) return;
        const uint16x8x4_t o = fours(original.pixel<uint16_t>(x, y), n);
        const uint16x8_t rest = vsubq_u16(vdupq_n_u16(255), m);
        const uint32x4_t blurred[2] = {vmull_u16(vget_low_u16(p.alpha), vget_low_u16(m)), vmull_high_u16(p.alpha, m)};
        const uint32x4_t sharp[2] = {vmull_u16(vget_low_u16(o.val[3]), vget_low_u16(rest)), vmull_high_u16(o.val[3], rest)};
        const uint32x4_t all[2] = {vaddq_u32(blurred[0], sharp[0]), vaddq_u32(blurred[1], sharp[1])};
        const uint16x8_t none = vcombine_u16(vmovn_u32(vceqzq_u32(all[0])), vmovn_u32(vceqzq_u32(all[1])));
        const auto pick = [](const uint32x4_t v[2], int i) { return i % 2 ? vget_high_u32(v[i / 2]) : vget_low_u32(v[i / 2]); };
        uint64x2_t sum[3][4], alpha[4];
        const Wide a[3] = {widen(p.colour[0]), widen(p.colour[1]), widen(p.colour[2])}, b[3] = {widen(o.val[0]), widen(o.val[1]), widen(o.val[2])};
        for (int i = 0; i < 4; ++i) {
            const uint32x2_t t = pick(all, i);
            const float64x2_t d = vcvtq_f64_u64(vmovl_u32(t));
            for (int k = 0; k < 3; ++k) {
                const uint32x4_t u[2] = {a[k].lo, a[k].hi}, v[2] = {b[k].lo, b[k].hi};
                const uint64x2_t s = vmlal_u32(vmlal_u32(vmovl_u32(vshr_n_u32(t, 1)), pick(u, i), pick(blurred, i)), pick(v, i), pick(sharp, i));
                sum[k][i] = vcvtq_u64_f64(vdivq_f64(vcvtq_f64_u64(s), d));  // below 2^53, so this is exact
            }
            alpha[i] = vshrq_n_u64(vmull_n_u32(vadd_u32(t, vdup_n_u32(127)), 0x04040405), 34);
        }
        for (int k = 0; k < 3; ++k) p.colour[k] = vbslq_u16(none, vdupq_n_u16(kNoColour), together(sum[k]));
        p.alpha = vbicq_u16(together(alpha), none);
    }

    void finish(Pixels p, int x, int y, int n) const {
        if (masked) sharpen(p, x, y, n);
        const uint16x8_t empty = vceqzq_u16(p.alpha);
        uint16x8_t visible[3] = {p.colour[0], p.colour[1], p.colour[2]};
        if (back && vminvq_u16(empty) == 0) {
            convert(back, p.colour, visible);
            for (int k = 0; k < 3; ++k) visible[k] = vbslq_u16(empty, p.colour[k], visible[k]);
        }
        uint16_t* const out = to.pixel<uint16_t>(x, y);
        const uint16x8x4_t plain = {{visible[0], visible[1], visible[2], p.alpha}};
        if (!keep) return putFours(out, n, plain);
        const bool crosses = y >= inside.top && y < inside.bottom && x < inside.right && x + n > inside.left;
        if (!crosses) {
            if (outside) putFours(out, n, plain);
            return;
        }
        static constexpr int16_t kColumns[kStep] = {0, 1, 2, 3, 4, 5, 6, 7};
        const int16x8_t column = vld1q_s16(kColumns);
        const auto from = int16_t(std::clamp(inside.left - x, 0, kStep)), until = int16_t(std::clamp(inside.right - x, 0, kStep));
        const uint16x8_t within = vandq_u16(vcgeq_s16(column, vdupq_n_s16(from)), vcltq_s16(column, vdupq_n_s16(until)));
        const uint16x8x4_t old = fours(out, n);
        uint16x8x4_t mixed = mix(p, visible, empty, old);
        for (int k = 0; k < 4; ++k) mixed.val[k] = vbslq_u16(within, mixed.val[k], outside ? plain.val[k] : old.val[k]);
        putFours(out, n, mixed);
    }

    // The last dab is still there; it counts for `keep`.
    uint16x8x4_t mix(const Pixels& p, const uint16x8_t visible[3], uint16x8_t empty, const uint16x8x4_t& old) const {
        const Wide a = widen(p.alpha), b = widen(old.val[3]);
        const uint32x4_t half = vdupq_n_u32(0x4000), one = vdupq_n_u32(kOne);
        const auto each = [&](uint32x4_t fresh, uint32x4_t before, uint32x4_t& alpha, uint32x4_t& take, uint32x4_t& give) {
            const uint32x4_t kept = vmulq_n_u32(before, keep), all = vaddq_u32(vmlaq_n_u32(kept, fresh, kOne - keep), half);
            alpha = vshrq_n_u32(all, 15);
            take = smallQuotient(vaddq_u32(kept, vshrq_n_u32(all, 16)), vmaxq_u32(alpha, vdupq_n_u32(1)));
            give = vsubq_u32(one, take);
        };
        Wide alpha, take, give;
        each(a.lo, b.lo, alpha.lo, take.lo, give.lo), each(a.hi, b.hi, alpha.hi, take.hi, give.hi);
        const uint16x8_t total = narrow(alpha), alone = vorrq_u16(vceqzq_u16(old.val[3]), vceqzq_u16(total));
        uint16x8x4_t out;
        out.val[3] = total;
        uint16x8_t before[3] = {old.val[0], old.val[1], old.val[2]}, mixed[3];
        if (there) convert(there, old.val, before);
        for (int k = 0; k < 3; ++k) mixed[k] = narrow(between(give, widen(p.colour[k]), take, widen(before[k])));
        if (back) {
            convert(back, mixed, mixed);
            const uint16x8_t onlyOld = vcombine_u16(vmovn_u32(vceqzq_u32(give.lo)), vmovn_u32(vceqzq_u32(give.hi)));
            for (int k = 0; k < 3; ++k) mixed[k] = vbslq_u16(onlyOld, old.val[k], mixed[k]);
        }
        for (int k = 0; k < 3; ++k) out.val[k] = vbslq_u16(empty, old.val[k], vbslq_u16(alone, visible[k], mixed[k]));
        return out;
    }
};

bool empty(const csp::Rect& r) { return r.right <= r.left || r.bottom <= r.top; }

void across(const Job& job, int radius, Picture from, Picture to, bool converts) {
    const csp::Rect area = job.area();
    const Across pass{area, from, to, job.mask(), job.weights(), radius, converts ? ColourCurve::to(curveTables(), job.linearity()) : ColourCurve()};
    forEachBand(area.bottom - area.top, area.right - area.left, kPixelsPerBand, [&](int first, int end) {
        for (int y = first; y < end; ++y) pass.row(area.top + y);
    });
}

void down(const Job& job, int radius, Picture from, Picture to, uint32_t keep, bool outside, bool masked, bool converts) {
    const csp::Rect area = job.area();
    void* const tables = converts ? curveTables() : nullptr;
    const Down pass{area, job.inside(), from, to, job.original(), job.mask(), job.weights(), radius, keep, outside, masked,
                    tables ? ColourCurve::to(tables, job.linearity()) : ColourCurve(), tables ? ColourCurve::back(tables, job.linearity()) : ColourCurve()};
    const int width = area.right - area.left;
    forEachBand((width + kStrip - 1) / kStrip, kStrip * (area.bottom - area.top), kPixelsPerBand, [&](int first, int end) {
        for (int s = first; s < end; ++s) pass.columns(area.left + s * kStrip, std::min(area.left + (s + 1) * kStrip, area.right));
    });
}

// The pictures and settings of a 4.1 job.
struct PlainJob : Job {
    Picture result() const { return {at<void*>(raw, 0x18)}; }
    Picture half() const { return {at<void*>(raw, 0x28)}; }
    int radius() const { return at<int>(raw, 0x3c); }
    uint32_t keep() const { return at<uint32_t>(raw, 0x40); }
    bool fits() const { return !empty(area()) && radius() >= 0 && radius() < 0x8000 && keep() <= kOne; }
};

}  // namespace

void blurAcross(void* raw, unsigned radius, void* const* from, void* const* to, int perceptual) {
    const Job job{raw};
    const bool converts = perceptual && job.perceptual();
    if (empty(job.area()) || !job.replaceable({*from}, {*to}, converts)) return g_cspBlurAcross(raw, radius, from, to, perceptual);
    across(job, int(uint16_t(radius)), {*from}, {*to}, converts);
}

void blurDown(void* raw, unsigned radius, void* const* from, void* const* to, unsigned keep, int outside, int masked, int perceptual) {
    const Job job{raw};
    const bool converts = perceptual && job.perceptual();
    if (empty(job.area()) || !job.replaceable({*from}, {*to}, converts)) return g_cspBlurDown(raw, radius, from, to, keep, outside, masked, perceptual);
    down(job, int(uint16_t(radius)), {*from}, {*to}, keep, outside != 0, masked != 0, converts);
}

void blurPlainAcross(void* raw) {
    const PlainJob job{raw};
    if (!job.fits() || !job.replaceable(job.original(), job.half(), job.perceptual())) return g_cspBlurPlainAcross(raw);
    across(job, job.radius(), job.original(), job.half(), job.perceptual());
}

void blurPlainDown(void* raw) {
    const PlainJob job{raw};
    if (!job.fits() || !job.replaceable(job.half(), job.result(), job.perceptual())) return g_cspBlurPlainDown(raw);
    const bool outside = csp::function<int (*)(void*)>(address::blurPlainOutside)(raw) != 0;
    down(job, job.radius(), job.half(), job.result(), job.keep(), outside, false, job.perceptual());
}

}  // namespace turbo
