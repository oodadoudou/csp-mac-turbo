// Rows of brushes that carry colours, for every kind of tip: CSP's compiled code versus ours. Usage: oracle_smear <thin arm64 CSP binary>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

#include "../src/mix.h"
#include "../src/pickup.h"
#include "../src/smear.h"
#include "../src/tips.h"
#include "curves.h"
#include "image.h"
#include "texture_settings.h"

using namespace turbo;
using csp::at;
using csp::inPlotter;

using RowFn = void (*)(void*, int, int, int, int);
template <class F>
RowFn row(F* f) { return reinterpret_cast<RowFn>(f); }
enum Family { kSmear, kColour, kBlur, kMix, kMask };
struct Case { const char* name; uint64_t original; RowFn ours; Family family; bool tip; int smooth = 0; };
static const Case kCases[] = {
    {"smear, sum", address::smearSum, row(smearSum), kSmear, false},
    {"smear, solid", address::smearSolid, row(smearSolid), kSmear, false},
    {"smear, round", address::smearRound, row(smearRound), kSmear, false},
    {"smear, tip", address::smearTip, row(smearTip), kSmear, true, 0},
    {"smear, tip, 4", address::smearTip, row(smearTip), kSmear, true, 1},
    {"colour, round", address::colourRound, row(colourRound), kColour, false},
    {"colour, tip", address::colourTip, row(colourTip), kColour, true, 0},
    {"colour, tip, 4", address::colourTip, row(colourTip), kColour, true, 1},
    {"blur, round", address::blurRound, row(blurRound), kBlur, false},
    {"blur, tip", address::blurTip, row(blurTip), kBlur, true, 0},
    {"blur, tip, 4", address::blurTip, row(blurTip), kBlur, true, 1},
    {"mix sum, round", address::mixSumRound, row(mixSumRound), kMix, false},
    {"mix sum, tip", address::mixSumTip, row(mixSumTip), kMix, true, 0},
    {"mix sum, tip, 4", address::mixSumTip, row(mixSumTip), kMix, true, 1},
    {"mix, any tip", address::mixTip, row(mixTip), kMix, true, 0},
    {"mix, any tip, 4", address::mixTip, row(mixTip), kMix, true, 1},
    {"mask, round", address::tipRoundFull, row(tipRoundFull), kMask, false},
    {"mask, any tip", address::tipImageNearestFull, row(tipImageNearestFull), kMask, true, 0},
    {"mask, any tip, 4", address::tipImageSmoothFull, row(tipImageSmoothFull), kMask, true, 1},
};

constexpr int kTable = 256, kTexture = 64, kGuard = 16;

// One of CSP's tiled surfaces with a single tile that is already in place. Every row is the same memory unless it has a pitch.
struct Surface {
    alignas(16) char raw[0x140]{};
    std::vector<uint8_t> bytes;
    size_t colours;
    Surface(int width, int height, int alphaBytes, int colourBytes, int flags, bool rows, std::mt19937& rng) : bytes(size_t(width) * height * (alphaBytes + colourBytes) + 64), colours(size_t(width) * height * alphaBytes) {
        for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(rng());
        at<void*>(raw, 0x50) = bytes.data();
        at<int>(raw, 0x80) = flags;
        at<int>(raw, 0x90) = int(colours);
        at<int>(raw, 0x94) = colourBytes, at<int>(raw, 0x9c) = alphaBytes;
        at<int>(raw, 0x98) = rows ? width * colourBytes : 0, at<int>(raw, 0xa0) = rows ? width * alphaBytes : 0;
    }
    template <class T>
    T* alpha() { return reinterpret_cast<T*>(bytes.data()); }
    template <class T>
    T* colour() { return reinterpret_cast<T*>(bytes.data() + colours); }
    void put(csp::Rect r) { at<csp::Rect>(raw, 0x28) = at<csp::Rect>(raw, 0x70) = r; }
    void point(long x) {
        at<void*>(raw, 0x58) = bytes.data() + x * at<int>(raw, 0x9c);
        at<void*>(raw, 0x60) = bytes.data() + colours + x * at<int>(raw, 0x94);
    }
    void vanish() { for (int o : {0x50, 0x58, 0x60}) at<void*>(raw, o) = nullptr; }
};

struct Look {
    int kind = 0;        // of the tip: plain, grey, coloured
    bool tiled = false;  // tip kept in tiles
};

struct Rig {
    alignas(16) char self[0x300]{}, tip[0x80]{}, texture[0xa0]{}, bitmap[0x40]{}, totals[0x48]{}, copy[0xc0]{}, picture[0x50]{};
    int width, copySide = 80 + int(0);
    Look look;
    std::vector<uint8_t> paper, bits, image;
    std::vector<uint16_t> table, copied;
    std::vector<uint32_t> fine;
    Surface layer, before, mask, maskBefore, picked, tiles;

    Rig(const Case& c, int w, int iw, int ih, Look l, int side, std::mt19937& rng)
        : width(w), copySide(side), look(l), paper(kTexture * kTexture), bits(64 * 64), image(size_t(iw) * ih * 4 + 4), table(kTable * kTable), copied(size_t(side) * side * 4), fine(table.size()),
          layer(w + kGuard, 1, 2, c.family == kColour ? 4 : 8, 0x20, false, rng), before(w + kGuard, 1, 2, c.family == kColour ? 4 : 8, 0x20, false, rng),
          mask(w + kGuard, 1, 2, 0, 1, false, rng), maskBefore(w + kGuard, 1, 2, 0, 1, false, rng),
          picked(w + kGuard, 1, 1, c.original == address::smearSolid || rng() % 4 ? 4 : 1, 0, false, rng), tiles(iw, ih, 1, l.kind == 2 ? 4 : 1, 0x20, true, rng) {
        const auto level = [&] { return uint16_t(rng() % 4 ? rng() % 0x8001 : rng() % 2 ? 0 : 0x8000); };
        for (Surface* s : {&layer, &before, &mask, &maskBefore}) for (int i = 0; i < w + kGuard; ++i) s->alpha<uint16_t>()[i] = level();
        at<int>(picked.raw, 0x80) = at<int>(picked.raw, 0x94) == 4 ? 0x20 : rng() % 4 ? 0x10 : 0;
        for (int i = 0; i < w + kGuard; ++i) if (rng() % 3 == 0) picked.alpha<uint8_t>()[i] = rng() % 2 ? 0 : 255;
        const int bytes = l.kind == 2 ? 4 : l.kind == 1 ? 2 : 1;
        for (int i = 0; i < iw * ih; ++i) {
            for (int k = 0; k < bytes; ++k) image[size_t(i * bytes + k)] = uint8_t(rng());
            if (rng() % 3 == 0) image[size_t(i * bytes + bytes - 1)] = tiles.alpha<uint8_t>()[i] = 0;
        }
        for (auto& v : paper) v = uint8_t(rng());
        for (auto& v : bits) v = uint8_t(rng());
        for (auto& v : copied) v = uint16_t(rng());
        for (size_t i = 3; i < copied.size(); i += 4) copied[i] = level();
        for (int r = 0; r < kTable; ++r)
            for (int k = 0; k < kTable; ++k) {
                const double d = hypot(r, k) / kTable, s = d >= 1 ? 0 : 32768 * (1 - d * d);
                table[r * kTable + k] = uint16_t(s), fine[r * kTable + k] = uint32_t(s);
            }
        at<void*>(self, 0x8) = tip, at<void*>(self, 0x20) = totals, at<void*>(self, 0x38) = texture, at<void*>(self, 0x50) = copy;
        at<void*>(self, 0xb8) = tiles.raw, at<void*>(self, 0xf0) = maskBefore.raw, at<void*>(self, 0x120) = before.raw;
        at<void*>(self, 0x140) = picked.raw, at<void*>(self, 0x148) = mask.raw, at<void*>(self, 0x150) = layer.raw;
        at<int>(self, 0x90) = !l.tiled;
        at<int>(self, inPlotter(0x228)) = l.kind == 2 ? 0x20 : l.kind == 1 ? 0x10 : 1;
        at<void*>(self, inPlotter(0x238)) = image.data();
        at<int>(self, inPlotter(0x240)) = iw * bytes, at<int>(self, inPlotter(0x244)) = bytes;
        at<int>(self, inPlotter(0x1f8)) = iw, at<int>(self, inPlotter(0x1fc)) = ih;
        at<int>(self, inPlotter(0x200)) = (iw << 15) - 1, at<int>(self, inPlotter(0x204)) = (ih << 15) - 1;
        tiles.put({0, 0, iw, ih});
        at<void*>(tip, 0x8) = table.data(), at<void*>(tip, 0x28) = fine.data(), at<int>(tip, 0x10) = kTable, at<int>(tip, 0x14) = 8;
        at<int>(bitmap, 0x10) = 40, at<uint8_t*>(bitmap, 0x28) = bits.data();
        at<int>(self, 0x170) = -10;
        at<int>(picture, 0x8) = at<int>(picture, 0xc) = side, at<int>(picture, 0x14) = side * 8, at<int>(picture, 0x28) = 8, at<void*>(picture, 0x40) = copied.data();
        at<void*>(copy, 0x18) = picture, at<int>(copy, 0x68 - layout::copyCut) = side;
    }
    void place(int left, long x) {
        for (Surface* s : {&layer, &before, &mask, &maskBefore, &picked}) {
            if (!at<void*>(s->raw, 0x50)) continue;
            s->put({left - int(x), -1000, left - int(x) + width + kGuard, 5000});
            s->point(x);
        }
    }
    void brush(const Case& c, std::mt19937& rng) {
        const auto level = [&] { return int(rng() % 3 ? rng() % 0x8001 : rng() % 3 ? 0x8000 : 0); };
        const bool bytes = c.family == kColour || c.family == kSmear;
        at<int>(self, inPlotter(0x1d0)) = c.smooth;
        for (int o : {0x24c, 0x250, 0x254, 0x25c, 0x260, 0x264}) at<int>(self, inPlotter(o)) = bytes ? rng() % 256 : rng() % 0x10000;
        for (int o : {0x284, 0x288, 0x28c, 0x294, 0x298, 0x29c}) at<int>(self, inPlotter(o)) = rng() % 0x10000;
        for (int o : {0x1e0, 0x1e4, 0x258, 0x27c, 0x280, 0x290}) at<int>(self, inPlotter(o)) = level();
        if (c.family == kMix) for (int o : {0x24c, 0x250, 0x254}) at<int>(self, inPlotter(o)) = level();
        for (int o : {0x1d8, 0x1dc, 0x1e8, 0x268, 0x2a0}) at<int>(self, inPlotter(o)) = rng() % 2;
        at<int>(self, inPlotter(0x1d4)) = rng() % 4 != 0;
        at<int>(self, inPlotter(0x26c)) = rng() % 4 == 0;
        at<int>(self, inPlotter(0x22c)) = look.tiled || rng() % 2, at<int>(self, inPlotter(0x230)) = look.tiled || rng() % 2;
        if (!look.kind && rng() % 3 == 0) at<int>(self, inPlotter(0x228)) = 0;
        if (c.family == kBlur || c.family == kMix) {
            if (rng() % 4 == 0) at<void*>(self, 0x148) = nullptr;
            if (rng() % 4 == 0) at<void*>(self, 0xf0) = nullptr;
        }
        if (rng() % 6 == 0) picked.vanish();
        at<void*>(self, 0x158) = rng() % 2 ? bitmap : nullptr;
        if (c.original == address::smearSolid) {  // CSP only uses it for the simplest brushes on a colour layer
            at<int>(self, inPlotter(0x1dc)) = at<int>(self, inPlotter(0x1e8)) = 0, at<void*>(self, 0x158) = nullptr;
            at<int>(picked.raw, 0x80) = 0x20, at<int>(picked.raw, 0x94) = 4;
        }
        at<int>(self, inPlotter(0x1f0)) = rng() % 2, at<int>(self, inPlotter(0x1f4)) = int(rng() % 5);
        at<int>(totals, 0x40) = rng() % 2, at<int>(totals, 0x44) = int(rng() % 5);
        if (rng() % 3 == 0 && c.family != kColour)  // the brush's own colour, here and there
            for (int i = 0; i < width + kGuard; ++i)
                if (rng() % 2) for (int k = 0; k < 3; ++k) layer.colour<uint16_t>()[4 * i + k] = uint16_t(at<int>(self, inPlotter(c.family == kSmear ? 0x29c : 0x254) - 4 * k));
        randomTexture(texture, paper.data(), kTexture, kTexture, int(rng() % 10), rng);
        at<int>(tip, 0x20) = rng() % 2;
        for (int o : {0x8, 0x10, 0x18, 0x20}) at<uint64_t>(totals, o) = rng();
        at<int>(totals, 0x28) = int(rng() % 1000);
        at<int>(copy, 0x94 - layout::copyCut) = int(rng() % 100) - 50, at<int>(copy, 0x98 - layout::copyCut) = int(rng() % 60) - 40;
    }
    void shape(double diameter, double cx, double cy, double angle, double squash) {
        const double s = 2.0 * kTable / diameter * 256;
        at<int64_t>(tip, 0x30) = llround(s), at<int64_t>(tip, 0x38) = llround(s * cx), at<int64_t>(tip, 0x40) = llround(s * cy);
        const double k[4] = {cos(angle), sin(angle), -sin(angle) * squash, cos(angle) * squash};
        for (int i = 0; i < 4; ++i) at<int>(tip, 0x4c + 4 * i) = int(lround(256 * k[i]));
    }
    // The blur of a round tip starts from a row of the tip that CSP has looked up already.
    void lookUp(int y) {
        const int r = int((at<int64_t>(tip, 0x30) * y - at<int64_t>(tip, 0x40)) >> 8);
        at<int>(tip, 0x48) = at<int>(self, inPlotter(0x1d8)) ? r : std::min(std::abs(r), kTable - 1) << 8;
    }
    void line(double u, double v, double du, double dv) {
        const auto q = [](double x, double k) { return int(lround(x * k)); };
        at<int>(self, inPlotter(0x208)) = q(u, 32768), at<int>(self, inPlotter(0x20c)) = q(v, 32768);
        at<int>(self, inPlotter(0x210)) = q(du, 16384), at<int>(self, inPlotter(0x214)) = q(dv, 16384);
        at<int>(self, inPlotter(0x218)) = q(u - dv / 2, 32768), at<int>(self, inPlotter(0x21c)) = q(v + du / 2, 32768);
        at<int>(self, inPlotter(0x220)) = q(du, 16384), at<int>(self, inPlotter(0x224)) = q(dv, 16384);
    }
    // Everything a row may change.
    std::vector<uint8_t> state() const {
        std::vector<uint8_t> all;
        const auto add = [&](const void* p, size_t n) { all.insert(all.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
        for (const Surface* s : {&layer, &mask}) add(s->bytes.data(), s->bytes.size());
        add(self, sizeof self), add(tip, sizeof tip), add(totals, sizeof totals);
        return all;
    }
    void restore(const std::vector<uint8_t>& all) {
        const uint8_t* from = all.data();
        const auto take = [&](void* p, size_t n) { memcpy(p, from, n), from += n; };
        for (Surface* s : {&layer, &mask}) take(s->bytes.data(), s->bytes.size());
        take(self, sizeof self), take(tip, sizeof tip), take(totals, sizeof totals);
    }
};

static bool verify(const Case& c, RowFn original, unsigned seed, char* report, size_t size) {
    constexpr int kRounds = 12000;
    std::mt19937 rng(seed);
    const auto unit = [&] { return (rng() % 100001) / 100000.0; };
    long pixels = 0;
    for (int round = 0; round < kRounds; ++round) {
        const int w = 1 + int(rng() % 200), left = int(rng() % 50) - 10, y = int(rng() % 50);
        const Look look{c.tip ? int(rng() % 3) : 0, c.tip && rng() % 2};
        Rig r(c, w, 1 + int(rng() % 40), 1 + int(rng() % 40), look, 20 + int(rng() % 40), rng);
        r.brush(c, rng);
        r.place(left, 0);
        r.shape(10 + unit() * 400, unit() * w, unit() * 40, unit() * 6.3, 1 + unit() * 5);
        if (c.family == kBlur) r.lookUp(y);
        r.line(unit() * 60 - 10, unit() * 60 - 10, unit() * 2 - 1, unit() * 2 - 1);
        const int strength = int(rng() % 4 ? rng() % 0x8001 : rng() % 2 ? 0x8000 : 0);
        const auto before = r.state();
        original(r.self, left, left + w - 1, y, strength);
        const auto expected = r.state();
        r.restore(before), r.place(left, 0);
        c.ours(r.self, left, left + w - 1, y, strength);
        if (const auto now = r.state(); now != expected) {
            const size_t at = size_t(std::mismatch(now.begin(), now.end(), expected.begin()).first - now.begin());
            snprintf(report, size, "%-18s DIFFERS in round %d, byte %zu: %d for %d; row of %d, surfaces %zu %zu; tip %d%s, texture %d, selection %d, perceptual %d, sums %d %d, continues %d\n", c.name, round, at, now[at], expected[at], w,
                     r.layer.bytes.size(), r.mask.bytes.size(), look.kind, look.tiled ? " tiled" : "", csp::at<int>(r.self, inPlotter(0x1e8)), csp::at<void*>(r.self, 0x158) != nullptr, csp::at<int>(r.self, inPlotter(0x1f0)), csp::at<int>(r.totals, 0x40), csp::at<int>(r.self, inPlotter(0x26c)), csp::at<int>(r.self, inPlotter(0x2a0)));
            return false;
        }
        pixels += w;
    }
    snprintf(report, size, "%-18s identical over %ld random pixels, %d rows\n", c.name, pixels, kRounds);
    return true;
}

// One 1000 px dab with paper texture, row by row in 256 px tiles like CSP does.
static double dabMs(const Case& c, RowFn f, Look look, bool perceptual, std::mt19937& rng) {
    constexpr int D = 1000, tile = 256;
    Rig r(c, D, 600, 600, look, D, rng);
    r.picked = Surface(D + kGuard, 1, 1, 4, 0x20, false, rng);
    r.brush(c, rng);
    r.shape(D, D / 2.0, D / 2.0, 0, 1);
    for (int o : {0x1d8, 0x2a0, 0x26c, 0x1dc}) at<int>(r.self, inPlotter(o)) = 0;
    at<void*>(r.self, 0x158) = nullptr;
    at<int>(r.self, inPlotter(0x1d4)) = at<int>(r.self, inPlotter(0x1e8)) = at<int>(r.self, inPlotter(0x268)) = 1;
    for (int o : {0x1e0, 0x27c, 0x290}) at<int>(r.self, inPlotter(o)) = 0x6000;
    for (int o : {0x1e4, 0x258}) at<int>(r.self, inPlotter(o)) = 0x4000;
    if (!look.kind) at<int>(r.self, inPlotter(0x228)) = 1;
    at<int>(r.picked.raw, 0x80) = 0x20;
    at<int>(r.texture, 0x48) = 1;
    at<int>(r.copy, 0x94 - layout::copyCut) = at<int>(r.copy, 0x98 - layout::copyCut) = 0;
    at<int>(r.self, inPlotter(0x1f0)) = at<int>(r.totals, 0x40) = perceptual, at<int>(r.totals, 0x44) = at<int>(r.self, inPlotter(0x1f4)) = 2;
    std::vector<double> t;
    for (int run = 0; run < 5; ++run) {
        const double t0 = nowMs();
        for (int y = 0; y < D; ++y)
            for (int x = 0; x < D; x += tile) {
                r.place(x, x);
                r.lookUp(y);
                r.line(x * 0.6, y * 0.6, 0.6, 0.001);
                f(r.self, x, std::min(x + tile, D) - 1, y, 0x4000);
            }
        t.push_back(nowMs() - t0);
    }
    std::nth_element(t.begin(), t.begin() + 2, t.end());
    return t[2];
}

// Mixing the picture under the dab with what the brush carries, row by row.
static bool verifyPickup(char* image) {
    const auto original = reinterpret_cast<void (*)(void* const*, int)>(image + (address::pickupMix - kBase));
    struct Job {
        void *carried, *picked;
        int pitch, left, right, top, inside[4];
        uint32_t ofCarried, ofPicked;
        int perceptual, linearity, copyOutside;
    };
    std::mt19937 rng(7);
    constexpr int kSide = 120, kRounds = 20000;
    std::vector<uint16_t> a(kSide * kSide * 4), b(a.size());
    for (int round = 0; round < kRounds; ++round) {
        const int row = int(rng() % kSide), left = int(rng() % kSide), right = int(rng() % (kSide + 1));
        const int x = int(rng() % kSide) - 9, y = int(rng() % kSide) - 9;
        const uint32_t take = rng() % 3 ? rng() % 0x8001 : rng() % 2 ? 0x8000 : 0;
        Job job{a.data(), b.data(), kSide * 4, left, right, int(rng() % 20) - 10, {x, y, x + int(rng() % 140) - 10, y + int(rng() % 140)}, take, 0x8000 - take, int(rng() % 2), int(rng() % 5), int(rng() % 2)};
        for (int i = 0; i < kSide * 4; ++i) {
            for (auto* p : {&a, &b}) (*p)[size_t(row * kSide * 4 + i)] = uint16_t(i % 4 < 3 ? rng() : rng() % 4 == 0 ? rng() % 3 : rng() % 4 ? rng() % 0x8001 : 0x8000);
        }
        void* const raw = &job;
        const std::vector<uint16_t> before(b.begin() + row * kSide * 4, b.begin() + (row + 1) * kSide * 4);
        original(&raw, row);
        const std::vector<uint16_t> expected(b.begin() + row * kSide * 4, b.begin() + (row + 1) * kSide * 4);
        std::copy(before.begin(), before.end(), b.begin() + row * kSide * 4);
        pickupMix(&raw, row);
        if (!std::equal(expected.begin(), expected.end(), b.begin() + row * kSide * 4)) return printf("pickup, mix        DIFFERS in round %d (perceptual %d)\n", round, job.perceptual), false;
    }
    return printf("pickup, mix        identical over %d rows\n", kRounds), true;
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_smear <thin arm64 CSP binary>\n"), 2;
    if (!address::smearTip) return printf("smear              not redirected in this version\n"), 0;
    char* image = loadImage(argv[1]);
    std::mt19937 rng(20261227);
    Curves curves(rng);
    csp::g_image = image;
    *csp::function<void**>(address::mixCurves) = curves.raw;
    const auto original = [&](const Case& c) { return reinterpret_cast<RowFn>(image + (c.original - kBase)); };
    const auto link = [&](auto& target, uint64_t address) { target = reinterpret_cast<std::remove_reference_t<decltype(target)>>(image + (address - kBase)); };
    link(g_cspMix.sumRound, address::mixSumRound);  // with a selection CSP's own code does the rest of a stroke
    constexpr int kCount = int(std::size(kCases)), kThreads = 4;
    static char reports[kCount][512];
    bool good[kCount];
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
        threads.emplace_back([&, t] { for (int i = t; i < kCount; i += kThreads) good[i] = verify(kCases[i], original(kCases[i]), unsigned(1000 + i), reports[i], sizeof reports[i]); });
    for (auto& t : threads) t.join();
    for (auto& r : reports) fputs(r, stdout);
    const bool pickup = verifyPickup(image);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    printf("\n%-18s %-9s %-10s %8s %8s %8s\n", "1000 px dab", "tip", "mixing", "CSP ms", "ours ms", "speedup");
    static const char* kKinds[] = {"plain", "grey", "coloured"};
    for (const Case& c : kCases)
        for (const int kind : {0, 1, 2})
            for (const bool perceptual : {false, true}) {
                if ((kind && !c.tip) || (perceptual && (c.family == kMask || c.family == kColour))) continue;
                const double a = dabMs(c, original(c), {kind, false}, perceptual, rng), b = dabMs(c, c.ours, {kind, false}, perceptual, rng);
                printf("%-18s %-9s %-10s %8.2f %8.2f %7.1fx\n", c.name, c.tip ? kKinds[kind] : "round", perceptual ? "perceptual" : "plain", a, b, a / b);
            }
    return pickup && std::all_of(good, good + kCount, [](bool g) { return g; }) ? 0 : 1;
}
