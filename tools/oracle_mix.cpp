// Rows of colour-mixing brushes: CSP's compiled code versus ours. Usage: oracle_mix <thin arm64 CSP binary>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/mix.h"
#include "curves.h"
#include "image.h"
#include "texture_settings.h"

using namespace turbo;
using csp::at;
using csp::inPlotter;

using RowFn = void (*)(void*, int, int, int, int);
enum Kind { kTip, kRound, kSolid };
struct Case { const char* name; uint64_t original; RowFn ours; Kind kind; bool smooth; };
static const Case kCases[] = {
    {"mix, tip, nearest", address::mixTip, reinterpret_cast<RowFn>(mixTip), kTip, false},
    {"mix, tip, 4 samples", address::mixTip, reinterpret_cast<RowFn>(mixTip), kTip, true},
    {"mix, round", address::mixRound, mixRound, kRound, false},
    {"mix, solid", address::mixSolid, mixSolid, kSolid, false},
};

constexpr int kTable = 256, kTexture = 64, kGuard = 16;

struct Rig {
    alignas(16) char self[0x300]{}, tip[0x80]{}, texture[0xa0]{}, bitmap[0x40]{}, totals[0x48]{};
    alignas(16) char layer[0x140]{}, before[0x140]{}, mask[0x140]{}, maskBefore[0x140]{};
    std::vector<uint8_t> paper, bits, image;
    std::vector<uint16_t> alpha, colour, oldAlpha, oldColour, stroke, oldStroke, table;
    std::vector<uint32_t> fine;

    Rig(int width, int iw, int ih, std::mt19937& rng)
        : paper(kTexture * kTexture), bits(64 * 64), image(size_t(iw) * ih), alpha(width + kGuard), colour(4 * (width + kGuard)), oldAlpha(alpha.size()),
          oldColour(colour.size()), stroke(alpha.size()), oldStroke(alpha.size()), table(kTable * kTable), fine(table.size()) {
        const auto level = [&] { return uint16_t(rng() % 4 ? rng() % 0x8001 : rng() % 2 ? 0 : 0x8000); };
        for (auto* v : {&alpha, &colour, &oldAlpha, &oldColour, &stroke, &oldStroke}) for (auto& p : *v) p = level();
        for (auto& v : image) v = rng() % 3 ? uint8_t(rng()) : 0;
        for (auto& v : paper) v = uint8_t(rng());
        for (auto& v : bits) v = uint8_t(rng());
        for (int r = 0; r < kTable; ++r)
            for (int c = 0; c < kTable; ++c) {
                const double d = hypot(r, c) / kTable, s = d >= 1 ? 0 : 32768 * (1 - d * d);
                table[r * kTable + c] = uint16_t(s), fine[r * kTable + c] = uint32_t(s);
            }
        at<void*>(self, 0x8) = tip;
        at<void*>(self, 0x20) = totals;
        at<void*>(self, 0x38) = texture;
        at<void*>(self, 0xf0) = maskBefore;
        at<void*>(self, 0x120) = before;
        at<void*>(self, 0x148) = mask;
        at<void*>(self, 0x150) = layer;
        at<int>(self, 0x90) = 1;
        at<void*>(self, inPlotter(0x238)) = image.data();
        at<int>(self, inPlotter(0x240)) = iw;
        at<int>(self, inPlotter(0x244)) = 1;
        at<int>(self, inPlotter(0x200)) = (iw << 15) - 1;
        at<int>(self, inPlotter(0x204)) = (ih << 15) - 1;
        at<void*>(tip, 0x8) = table.data();
        at<void*>(tip, 0x28) = fine.data();
        at<int>(tip, 0x10) = kTable;
        at<int>(tip, 0x14) = 8;
        at<int>(bitmap, 0x10) = 40;
        at<uint8_t*>(bitmap, 0x28) = bits.data();
        at<int>(self, 0x170) = -10;
        point(0);
    }
    void point(long x) {
        at<void*>(layer, 0x58) = alpha.data() + x, at<void*>(layer, 0x60) = colour.data() + 4 * x;
        at<void*>(before, 0x58) = oldAlpha.data() + x, at<void*>(before, 0x60) = oldColour.data() + 4 * x;
        at<void*>(mask, 0x58) = stroke.data() + x;
        at<void*>(maskBefore, 0x58) = oldStroke.data() + x;
    }
    void brush(const Case& c, std::mt19937& rng) {
        const auto level = [&] { return int(rng() % 3 ? rng() % 0x8001 : 0x8000); };
        at<int>(self, inPlotter(0x1d0)) = c.smooth;
        for (int o : {0x1e4, 0x24c, 0x250, 0x254, 0x258}) at<int>(self, inPlotter(o)) = level();
        at<int>(self, inPlotter(0x1d4)) = rng() % 4 != 0;
        at<int>(self, inPlotter(0x1d8)) = rng() % 2;
        at<int>(self, inPlotter(0x2a0)) = rng() % 2;
        at<int>(self, inPlotter(0x22c)) = rng() % 2;
        at<int>(self, inPlotter(0x230)) = rng() % 2;
        at<int>(self, inPlotter(0x1e8)) = rng() % 2;
        if (rng() % 4 == 0) at<void*>(self, 0x148) = nullptr;
        if (rng() % 4 == 0) at<void*>(self, 0xf0) = nullptr;
        at<void*>(self, 0x158) = rng() % 2 ? bitmap : nullptr;
        at<int>(self, inPlotter(0x1f0)) = rng() % 2, at<int>(self, inPlotter(0x1f4)) = int(rng() % 5);
        at<int>(totals, 0x40) = rng() % 2, at<int>(totals, 0x44) = rng() % 2 ? at<int>(self, inPlotter(0x1f4)) : int(rng() % 5);
        if (rng() % 3 == 0)  // the brush's own colour, here and there
            for (size_t i = 0; i < alpha.size(); ++i)
                if (rng() % 2) for (int k = 0; k < 3; ++k) colour[4 * i + size_t(k)] = uint16_t(at<int>(self, inPlotter(0x254) - 4 * k));
        randomTexture(texture, paper.data(), kTexture, kTexture, int(rng() % 10), rng);
        at<int>(tip, 0x20) = rng() % 2;
        for (int o : {0x8, 0x10, 0x18, 0x20}) at<uint64_t>(totals, o) = rng();
        at<int>(totals, 0x28) = int(rng() % 1000);
    }
    void shape(double diameter, double cx, double cy, double angle, double squash) {
        const double s = 2.0 * kTable / diameter * 256;
        at<int64_t>(tip, 0x30) = llround(s), at<int64_t>(tip, 0x38) = llround(s * cx), at<int64_t>(tip, 0x40) = llround(s * cy);
        const double k[4] = {cos(angle), sin(angle), -sin(angle) * squash, cos(angle) * squash};
        for (int i = 0; i < 4; ++i) at<int>(tip, 0x4c + 4 * i) = int(lround(256 * k[i]));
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
        for (const auto* v : {&alpha, &colour, &stroke}) add(v->data(), v->size() * 2);
        add(self, sizeof self), add(tip, sizeof tip), add(totals, sizeof totals);
        return all;
    }
    void restore(const std::vector<uint8_t>& all) {
        const uint8_t* from = all.data();
        const auto take = [&](void* p, size_t n) { memcpy(p, from, n), from += n; };
        for (auto* v : {&alpha, &colour, &stroke}) take(v->data(), v->size() * 2);
        take(self, sizeof self), take(tip, sizeof tip), take(totals, sizeof totals);
    }
};

static bool verify(const Case& c, RowFn original, std::mt19937& rng) {
    constexpr int kRounds = 20000;
    const auto unit = [&] { return (rng() % 100001) / 100000.0; };
    long pixels = 0;
    for (int round = 0; round < kRounds; ++round) {
        const int w = 1 + int(rng() % 256), left = int(rng() % 50) - 10, y = int(rng() % 50);
        Rig r(w, 1 + int(rng() % 40), 1 + int(rng() % 40), rng);
        r.brush(c, rng);
        r.shape(10 + unit() * 400, unit() * w, unit() * 40, unit() * 6.3, 1 + unit() * 5);
        r.line(unit() * 60 - 10, unit() * 60 - 10, unit() * 2 - 1, unit() * 2 - 1);
        const int strength = int(rng() % 4 ? rng() % 0x8001 : rng() % 2 ? 0x8000 : 0);
        const auto before = r.state();
        original(r.self, left, left + w - 1, y, strength);
        const auto expected = r.state();
        r.restore(before);
        c.ours(r.self, left, left + w - 1, y, strength);
        if (r.state() != expected) {
            const auto now = r.state();
            const size_t at = size_t(std::mismatch(now.begin(), now.end(), expected.begin()).first - now.begin());
            printf("%-20s DIFFERS in round %d, byte %zu; row of %d, plane of %zu\n", c.name, round, at, w, r.alpha.size() * 2);
            return false;
        }
        pixels += w;
    }
    printf("%-20s identical over %ld random pixels, %d rows\n", c.name, pixels, kRounds);
    return true;
}

// One 1000 px dab with paper texture, row by row in 256 px tiles like CSP does.
static double dabMs(const Case& c, RowFn f, bool textured, bool perceptual, std::mt19937& rng) {
    constexpr int D = 1000, tile = 256;
    Rig r(D, 600, 600, rng);
    r.brush(c, rng);
    r.shape(D, D / 2.0, D / 2.0, 0, 1);
    for (int o : {0x1d8, 0x2a0}) at<int>(r.self, inPlotter(o)) = 0;
    for (int o : {0x148, 0x158}) at<void*>(r.self, inPlotter(o)) = nullptr;
    at<int>(r.self, inPlotter(0x1d4)) = 1, at<int>(r.self, inPlotter(0x1e8)) = textured, at<int>(r.self, inPlotter(0x258)) = 0x4000, at<int>(r.self, inPlotter(0x1e4)) = 0x4000;
    at<int>(r.texture, 0x48) = 1;
    at<int>(r.self, inPlotter(0x1f0)) = at<int>(r.totals, 0x40) = perceptual, at<int>(r.totals, 0x44) = at<int>(r.self, inPlotter(0x1f4)) = 2;
    std::vector<double> t;
    for (int run = 0; run < 7; ++run) {
        const double t0 = nowMs();
        for (int y = 0; y < D; ++y)
            for (int x = 0; x < D; x += tile) {
                r.point(x);
                r.line(x * 0.6, y * 0.6, 0.6, 0.001);
                f(r.self, x, std::min(x + tile, D) - 1, y, 0x4000);
            }
        t.push_back(nowMs() - t0);
    }
    std::nth_element(t.begin(), t.begin() + 3, t.end());
    return t[3];
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_mix <thin arm64 CSP binary>\n"), 2;
    if (!address::mixTip) return printf("mix                  not redirected in this version\n"), 0;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    char* image = loadImage(argv[1]);
    std::mt19937 rng(20261227);
    Curves curves(rng);
    csp::g_image = image;
    *csp::function<void**>(address::mixCurves) = curves.raw;
    bool ok = true;
    const auto original = [&](const Case& c) { return reinterpret_cast<RowFn>(image + (c.original - kBase)); };
    for (const Case& c : kCases) ok &= verify(c, original(c), rng);
    printf("\n%-20s %-10s %-10s %8s %8s %8s\n", "1000 px dab", "texture", "mixing", "CSP ms", "ours ms", "speedup");
    for (const Case& c : kCases)
        for (const bool perceptual : {false, true})
            for (const bool textured : {false, true}) {
                if (textured && c.kind == kSolid) continue;
                const double a = dabMs(c, original(c), textured, perceptual, rng), b = dabMs(c, c.ours, textured, perceptual, rng);
                printf("%-20s %-10s %-10s %8.2f %8.2f %7.1fx\n", c.name, textured ? "yes" : "no", perceptual ? "perceptual" : "plain", a, b, a / b);
            }
    return ok ? 0 : 1;
}
