#include "paint.h"

#include <arm_neon.h>

#include <algorithm>
#include <cstring>
#include <type_traits>
#include <vector>

#include "edge.h"
#include "pool.h"
#include "texture.h"

namespace turbo {

CspPaint g_cspPaint{};

namespace {

constexpr int kMaxWidth = 256;
constexpr int kPixelsPerBand = 8192;  // about 30 us of work
constexpr uint32_t kOne = 0x8000;

struct Quad {
    uint32x4_t a, c[3];  // alpha and colour of four pixels
};

struct Brush {
    uint32x4_t m, c[3];
    uint32x4_t touched;
};

inline uint32x4_t dup(uint32_t v) { return vdupq_n_u32(v); }

// n / 255 and n / 65025 for any 32-bit n.
template <uint32_t Magic, int Shift>
inline uint32x4_t divide(uint32x4_t n) {
    const uint32x4_t k = dup(Magic);
    const uint64x2_t lo = vmull_u32(vget_low_u32(n), vget_low_u32(k)), hi = vmull_high_u32(n, k);
    return vshrq_n_u32(vuzp2q_u32(vreinterpretq_u32_u64(lo), vreinterpretq_u32_u64(hi)), Shift);
}

// Numerator < 2^23 and divisor < 2^8: a correctly rounded float quotient never reaches the next integer.
inline uint32x4_t smallQuotient(uint32x4_t n, uint32x4_t d) {
    return vcvtq_u32_f32(vdivq_f32(vcvtq_f32_u32(n), vcvtq_f32_u32(d)));
}

struct Settings {
    bool writesAlpha;
    bool skipSame;      // leave pixels that already show the brush colour
    bool restoreEmpty;  // coverage that ends up as zero brings the backup back
};

struct Normal {
    static Quad blend(const Brush& b, const Quad& under, const Quad& now, const Settings& s) {
        const uint32x4_t one = dup(kOne), rounding = dup(0x4000);
        const uint32x4_t opaque = vcgeq_u32(b.m, one), empty = vceqzq_u32(under.a);
        uint32x4_t w = b.m, a = now.a, keep = vdupq_n_u32(0), solid = opaque;
        if (s.writesAlpha) {
            const uint32x4_t full = vmulq_n_u32(b.m, 255);
            const uint32x4_t sum = vshrq_n_u32(vaddq_u32(vmlaq_u32(full, vsubq_u32(one, b.m), under.a), rounding), 15);
            w = smallQuotient(full, sum);
            a = vbslq_u32(opaque, dup(255), vbslq_u32(empty, vshrq_n_u32(vsubq_u32(b.m, dup(1)), 7), sum));
            solid = vorrq_u32(opaque, empty);
        } else {
            keep = vbicq_u32(empty, opaque);
        }
        if (s.skipSame) {
            const uint32x4_t same = vandq_u32(vandq_u32(vceqq_u32(now.c[0], b.c[0]), vceqq_u32(now.c[1], b.c[1])), vceqq_u32(now.c[2], b.c[2]));
            keep = vorrq_u32(keep, same);
        }
        Quad out{a, {}};
        const uint32x4_t rest = vsubq_u32(one, w);
        for (int k = 0; k < 3; ++k) {
            const uint32x4_t mixed = vshrq_n_u32(vaddq_u32(vmlaq_u32(vmulq_u32(under.c[k], rest), b.c[k], w), rounding), 15);
            out.c[k] = vbslq_u32(solid, b.c[k], vbslq_u32(keep, now.c[k], mixed));
        }
        return out;
    }
};

struct Multiply {
    static constexpr int32_t kUnit = 255 << 15;

    // Truncating v / kUnit for |v| < 2^31.
    static int32x4_t scaleDown(int32x4_t v) {
        const uint32x4_t size = vshrq_n_u32(vreinterpretq_u32_s32(vabsq_s32(v)), 15);
        const int32x4_t q = vreinterpretq_s32_u32(vshrq_n_u32(vmulq_n_u32(size, 0x8081), 23));
        const int32x4_t sign = vshrq_n_s32(v, 31);
        return vsubq_s32(veorq_s32(q, sign), sign);
    }

    // Truncating (v * a + half) / (sum * kUnit); all values are integers far below 2^53, so doubles are exact.
    static int32x4_t scaleDown(int32x4_t v, uint32x4_t a, uint32x4_t sum) {
        const auto half = [](int32x2_t v2, uint32x2_t a2, uint32x2_t s2) {
            const uint64x2_t div = vmull_n_u32(s2, uint32_t(kUnit));
            const int64x2_t num = vaddq_s64(vmull_s32(v2, vreinterpret_s32_u32(a2)), vreinterpretq_s64_u64(vshrq_n_u64(div, 1)));
            return vmovn_s64(vcvtq_s64_f64(vdivq_f64(vcvtq_f64_s64(num), vcvtq_f64_u64(div))));
        };
        return vcombine_s32(half(vget_low_s32(v), vget_low_u32(a), vget_low_u32(sum)),
                            half(vget_high_s32(v), vget_high_u32(a), vget_high_u32(sum)));
    }

    static Quad blend(const Brush& b, const Quad& under, const Quad& now, const Settings& s) {
        const uint32x4_t full = dup(255);
        const uint32x4_t opaque = vcgeq_u32(b.m, dup(kOne)), empty = vceqzq_u32(under.a);
        const uint32x4_t a = s.writesAlpha ? under.a : full;
        const uint32x4_t sum = vsraq_n_u32(a, vaddq_u32(vmulq_u32(vsubq_u32(full, a), b.m), dup(0x4000)), 15);
        const bool flat = vminvq_u32(a) == 255;
        Quad out{now.a, {}};
        if (s.writesAlpha) out.a = vbslq_u32(empty, vshrq_n_u32(vsubq_u32(b.m, dup(1)), 7), vbslq_u32(opaque, full, sum));
        for (int k = 0; k < 3; ++k) {
            const int32x4_t c = vreinterpretq_s32_u32(b.c[k]), u = vreinterpretq_s32_u32(under.c[k]);
            const int32x4_t dark = vsubq_s32(vdupq_n_s32(kUnit), vmulq_s32(vsubq_s32(vdupq_n_s32(255), c), vreinterpretq_s32_u32(b.m)));
            const int32x4_t v = vmlsq_s32(vmulq_n_s32(c, kUnit), u, dark);
            const int32x4_t q = flat ? scaleDown(vaddq_s32(v, vdupq_n_s32(kUnit / 2))) : scaleDown(v, a, sum);
            const uint32x4_t soft = vreinterpretq_u32_s32(vminq_s32(vsubq_s32(c, q), vdupq_n_s32(255)));
            const uint32x4_t share = vmlsq_u32(dup(65025), a, vsubq_u32(full, under.c[k]));
            const uint32x4_t hard = divide<0x81018203u, 15>(vaddq_u32(vmulq_u32(share, b.c[k]), dup(0x7f00)));
            out.c[k] = vbslq_u32(empty, s.writesAlpha ? b.c[k] : now.c[k], vbslq_u32(opaque, hard, soft));
        }
        return out;
    }
};

struct Line {
    uint8_t *alpha, *colour;
};

struct Eight {
    uint8x8_t a;
    uint8x8x4_t c;
    explicit Eight(const Line& l) : a(vld1_u8(l.alpha)), c(vld4_u8(l.colour)) {}
    template <bool High>
    Quad quad() const {
        const auto widen = [](uint8x8_t v) {
            const uint16x8_t w = vmovl_u8(v);
            return High ? vmovl_high_u16(w) : vmovl_u16(vget_low_u16(w));
        };
        return {widen(a), {widen(c.val[0]), widen(c.val[1]), widen(c.val[2])}};
    }
};

inline uint8x8_t narrow(uint32x4_t lo, uint32x4_t hi) { return vmovn_u16(vcombine_u16(vmovn_u32(lo), vmovn_u32(hi))); }

struct Buffers {
    alignas(16) uint32_t m[kMaxWidth + 8], red[kMaxWidth + 8], green[kMaxWidth + 8], blue[kMaxWidth + 8];
    alignas(16) uint32_t scratch[kMaxWidth + 8];
    uint16_t touched[kMaxWidth + 8];

    template <bool High>
    Brush brush(int i) const {
        const int at = i + (High ? 4 : 0);
        const uint32x4_t t = vmovl_u16(vld1_u16(touched + at));
        return {vld1q_u32(m + at), {vld1q_u32(blue + at), vld1q_u32(green + at), vld1q_u32(red + at)}, vtstq_u32(t, t)};
    }
};

template <class Mode>
inline void blend8(const Buffers& b, int i, const Line& dst, const Line& bak, const Settings& s) {
    const Brush lo = b.brush<false>(i), hi = b.brush<true>(i);
    if (vmaxvq_u32(vorrq_u32(lo.touched, hi.touched)) == 0) return;
    const Eight now(dst), under(bak);
    const auto finish = [&](const Brush& brush, const Quad& u, const Quad& n) {
        Quad q = Mode::blend(brush, u, n, s);
        const uint32x4_t live = vandq_u32(brush.touched, vtstq_u32(brush.m, brush.m));
        const uint32x4_t back = s.restoreEmpty ? vbicq_u32(brush.touched, live) : vdupq_n_u32(0);
        const auto pick = [&](uint32x4_t painted, uint32x4_t backup, uint32x4_t current) {
            return vbslq_u32(live, painted, vbslq_u32(back, backup, current));
        };
        return Quad{pick(q.a, u.a, n.a), {pick(q.c[0], u.c[0], n.c[0]), pick(q.c[1], u.c[1], n.c[1]), pick(q.c[2], u.c[2], n.c[2])}};
    };
    const Quad a = finish(lo, under.quad<false>(), now.quad<false>());
    const Quad z = finish(hi, under.quad<true>(), now.quad<true>());
    const uint8x8x4_t colour = {{narrow(a.c[0], z.c[0]), narrow(a.c[1], z.c[1]), narrow(a.c[2], z.c[2]), now.c.val[3]}};
    vst4_u8(dst.colour, colour);
    if (s.writesAlpha) vst1_u8(dst.alpha, narrow(a.a, z.a));
}

template <class Mode>
void blendRow(const Buffers& b, int width, Line dst, Line bak, const Settings& s) {
    int i = 0;
    for (; i + 8 <= width; i += 8) blend8<Mode>(b, i, {dst.alpha + i, dst.colour + i * 4}, {bak.alpha + i, bak.colour + i * 4}, s);
    const size_t n = size_t(width - i);
    if (!n) return;
    uint8_t dstA[8] = {}, dstC[32] = {}, bakA[8] = {}, bakC[32] = {};
    memcpy(dstA, dst.alpha + i, n);
    memcpy(dstC, dst.colour + i * 4, n * 4);
    memcpy(bakA, bak.alpha + i, n);
    memcpy(bakC, bak.colour + i * 4, n * 4);
    blend8<Mode>(b, i, {dstA, dstC}, {bakA, bakC}, s);
    memcpy(dst.alpha + i, dstA, n);
    memcpy(dst.colour + i * 4, dstC, n * 4);
}

void loadColours(const csp::Block& source, long y, int width, Buffers& b) {
    const uint8_t* line = source.plane1() + y * source.pitch1();
    const bool deep = source.bytesPerSample1() == 2;
    const int step = deep ? 8 : 4, sample = deep ? 2 : 1, high = deep ? 1 : 0;
    if (deep) line = source.plane1() + y * (source.pitch1() / 2) * 2;
    for (int i = 0; i < width; ++i, line += step) {
        b.blue[i] = line[high];
        b.green[i] = line[sample + high];
        b.red[i] = line[sample * 2 + high];
    }
}

bool reached(const uint16_t* line, int width) {
    uint16_t any = 0;
    for (int i = 0; i < width; ++i) any |= line[i];
    return any != 0;
}

// Everything the rows of one tile have in common. Read-only while bands of rows run at the same time.
struct Tile {
    csp::Composite c;
    csp::Rect rc;
    csp::Block dst, src, mask, colours, selection;
    Settings settings;
    void* texture;
    const uint8_t* samples;  // of a tiled texture, taken beforehand
    EdgeTile edge;
    bool hasEdge, perPixel, black;

    int width() const { return rc.right - rc.left; }
    const uint16_t* coverage(long y) const { return reinterpret_cast<const uint16_t*>(mask.plane0() + y * (mask.pitch0() & ~1)); }
    void fillColour(Buffers& b) const {
        std::fill_n(b.red, width(), black ? 0 : c.red());
        std::fill_n(b.green, width(), black ? 0 : c.green());
        std::fill_n(b.blue, width(), black ? 0 : c.blue());
    }
    void sampleTexture(uint8_t* out) const {
        for (int y = 0; y < rc.bottom - rc.top; ++y)
            if (reached(coverage(y), width())) textureSamples(texture, rc.left, rc.top + y, width(), out + y * kMaxWidth);
    }
    void applyTexture(int y, const uint16_t* line, Buffers& b) const {
        uint8_t own[kMaxWidth];
        const uint8_t* taken = samples ? samples + y * kMaxWidth : own;
        if (!samples) textureSamples(texture, rc.left, rc.top + y, width(), own);
        textureApply(texture, taken, width(), b.m, b.scratch);
        for (int i = 0; i < width(); ++i) b.m[i] = line[i] ? b.scratch[i] : 0;
    }
};

template <class Mode>
void paintRow(const Tile& t, int y, Buffers& b) {
    const int width = t.width();
    const uint16_t* line = t.coverage(y);
    if (!reached(line, width)) return;
    const uint32_t opacity = t.c.opacity();
    memcpy(b.touched, line, size_t(width) * 2);
    for (int i = 0; i < width; ++i) b.m[i] = line[i] * opacity >> 15;
    if (t.perPixel) loadColours(t.colours, y, width, b);
    else if (t.hasEdge) t.fillColour(b);  // the edge darkened the previous row
    if (t.texture) t.applyTexture(y, line, b);
    if (t.hasEdge) edgeRow(t.edge, t.rc.top + y, {b.m, b.red, b.green, b.blue, b.touched});
    if (t.selection && t.selection.plane0()) {
        const uint8_t* chosen = t.selection.plane0() + long(y) * t.selection.pitch0();
        for (int i = 0; i < width; ++i) b.m[i] = b.m[i] * chosen[i] / 255;
    }
    const auto at = [y](const csp::Block& block) { return Line{block.plane0() + long(y) * block.pitch0(), block.plane1() + long(y) * block.pitch1()}; };
    blendRow<Mode>(b, width, at(t.dst), at(t.src), t.settings);
}

template <class Mode>
void paint(const csp::Composite& c, const csp::Rect& rc, bool usesColours, Settings s) {
    const csp::Block bak = c.backup(), colours = c.colours();
    const bool hasBackup = bak && bak.plane0();
    s.writesAlpha = c.writesAlpha() != 0;
    const bool alwaysRestores = layout::edgeApart && c.edge();  // since 5.1, even where transparency is locked
    s.restoreEmpty = s.restoreEmpty && hasBackup && (s.writesAlpha || alwaysRestores);
    const bool perPixel = usesColours && colours && colours.plane1();
    Tile tile{c, rc, c.dst(), hasBackup ? bak : c.dst(), c.mask(), colours, c.selection(), s, c.texture(), nullptr, {}, false, perPixel,
              usesColours && !perPixel && !std::is_same_v<Mode, Multiply>};  // CSP starts from zero here
    thread_local std::vector<uint8_t> samples;
    if (tile.texture && textureIsTiled(tile.texture)) {
        samples.resize(size_t(rc.bottom - rc.top) * kMaxWidth);
        tile.sampleTexture(samples.data());
        tile.samples = samples.data();
    }
    if (void* edge = c.edge()) {
        tile.edge = solveEdge(edge, rc);
        tile.hasEdge = true;
    }
    const int rows = rc.bottom - rc.top, shared = tile.hasEdge ? tile.edge.end - rc.top : rows;
    const auto band = [&tile](int from, int to) {
        Buffers b;
        memset(b.touched, 0, sizeof b.touched);
        if (!tile.perPixel) tile.fillColour(b);
        for (int y = from; y < to; ++y) paintRow<Mode>(tile, y, b);
    };
    if (shared > 0) forEachBand(shared, tile.width(), kPixelsPerBand, band);
    if (shared < rows) band(shared, rows);
}

bool covered(const csp::Composite& c, const csp::Rect& rc) {
    return rc.right - rc.left <= kMaxWidth && !c.mixesSecondBrush() && !c.otherEdge() && c.mask() && c.mask().plane0() &&
           std::max({c.red(), c.green(), c.blue()}) <= 255 && c.opacity() <= kOne;
}

template <class Mode>
void run(void* self, uint64_t lt, uint64_t rb, PaintFn csp, bool usesColours, const Settings& s) {
    const csp::Composite c{self};
    const csp::Rect rc = csp::unpack(lt, rb);
    if (covered(c, rc)) paint<Mode>(c, rc, usesColours, s);
    else csp(self, lt, rb);
}

}  // namespace

void paintNormal(void* self, uint64_t lt, uint64_t rb) { run<Normal>(self, lt, rb, g_cspPaint.normal, false, {false, true, false}); }

void paintNormalColours(void* self, uint64_t lt, uint64_t rb) {
    run<Normal>(self, lt, rb, g_cspPaint.normalColours, true, {false, true, false});
}

void paintMultiply(void* self, uint64_t lt, uint64_t rb) { run<Multiply>(self, lt, rb, g_cspPaint.multiply, true, {false, false, true}); }

}  // namespace turbo
