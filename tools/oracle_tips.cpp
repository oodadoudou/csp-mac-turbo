// Brush tip loops: CSP's compiled code versus ours. Usage: oracle_tips <thin arm64 CSP binary>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "../src/csp_layout.h"
#include "../src/tips.h"
#include "image.h"
#include "texture_settings.h"

using namespace turbo;
using csp::at;

using RowFn = void (*)(void*, int, int, int, unsigned);
struct Case { const char* name; uint64_t original; RowFn ours; bool image; bool full = false; };
static const Case kCases[] = {
    {"solid", address::tipSolid, tipSolid, false},
    {"round", address::tipRound, tipRound, false},
    {"round, rotated", address::tipRoundRotated, tipRoundRotated, false},
    {"image, nearest", address::tipImageNearest, reinterpret_cast<RowFn>(tipImageNearest), true},
    {"image, 4 samples", address::tipImageSmooth, reinterpret_cast<RowFn>(tipImageSmooth), true},
    {"textured, nearest", address::tipImageNearestFull, reinterpret_cast<RowFn>(tipImageNearestFull), true, true},
    {"textured, 4 samples", address::tipImageSmoothFull, reinterpret_cast<RowFn>(tipImageSmoothFull), true, true},
};

constexpr int kTable = 512;
static const std::vector<uint16_t> kRoundTable = [] {
    std::vector<uint16_t> t(kTable * kTable);
    for (int r = 0; r < kTable; ++r)
        for (int c = 0; c < kTable; ++c) { const double d = hypot(r, c) / kTable; t[r * kTable + c] = d >= 1 ? 0 : uint16_t(32768 * (1 - d * d)); }
    return t;
}();

struct Rig {
    alignas(16) char self[0x300]{}, tip[0x80]{}, blockDst[0x140]{}, blockFloor[0x140]{}, texture[0xa0]{}, bitmap[0x40]{};
    std::vector<uint8_t> paper = std::vector<uint8_t>(64 * 64), bits = std::vector<uint8_t>(64 * 64);
    std::vector<uint16_t> dst, floor;
    std::vector<uint8_t> image;
    int imgW, imgH;
    Rig(int width, int iw, int ih, std::mt19937& rng) : dst(width + 32), floor(width + 32), image(size_t(iw) * ih), imgW(iw), imgH(ih) {
        for (auto& v : image) v = rng() % 3 ? uint8_t(rng()) : 0;
        at<void*>(self, 0x8) = tip;
        at<void*>(self, 0x148) = blockDst;
        at<void*>(self, 0xf0) = blockFloor;
        at<void*>(self, csp::inPlotter(0x238)) = image.data();
        at<int>(self, csp::inPlotter(0x240)) = iw;
        at<int>(self, csp::inPlotter(0x244)) = 1;
        at<int>(self, csp::inPlotter(0x200)) = (iw << 15) - 1;
        at<int>(self, csp::inPlotter(0x204)) = (ih << 15) - 1;
        at<const void*>(tip, 0x8) = kRoundTable.data();
        at<int>(tip, 0x10) = kTable;
        at<int>(tip, 0x14) = 9;
        point(dst.data(), floor.data());
    }
    // Paper texture (mode < 0: random) and selection bitmap for the full-featured image tips.
    void dress(int mode, bool selection, std::mt19937& rng) {
        for (auto& v : paper) v = uint8_t(rng());
        for (auto& v : bits) v = uint8_t(rng());
        randomTexture(texture, paper.data(), 64, 64, mode < 0 ? int(rng() % 10) : mode, rng);
        at<int>(self, 0x90) = 1;
        at<int>(self, csp::inPlotter(0x1e8)) = mode >= 0 || rng() % 4 != 0;
        at<void*>(self, 0x38) = texture;
        at<int>(bitmap, 0x10) = 40;
        at<uint8_t*>(bitmap, 0x28) = bits.data();
        at<void*>(self, 0x158) = selection ? bitmap : nullptr;
        at<int>(self, 0x170) = -10;
        at<int>(self, 0x174) = 0;
    }
    void point(uint16_t* d, uint16_t* f) { at<void*>(blockDst, 0x58) = d; at<void*>(blockFloor, 0x58) = f; }
    void shape(double diameter, double cx, double cy, double angle, double squash) {  // tip-space transform
        const double s = 2.0 * kTable / diameter * 256;
        at<int64_t>(tip, 0x30) = llround(s);
        at<int64_t>(tip, 0x38) = llround(s * cx);
        at<int64_t>(tip, 0x40) = llround(s * cy);
        const double k[4] = {cos(angle), sin(angle), -sin(angle) * squash, cos(angle) * squash};
        for (int i = 0; i < 4; ++i) at<int>(tip, 0x4c + (i == 1 ? 4 : i == 2 ? 8 : i == 3 ? 12 : 0)) = int(lround(256 * k[i]));
    }
    void line(double u, double v, double du, double dv) {
        const auto q = [](double x, double k) { return int(lround(x * k)); };
        at<int>(self, csp::inPlotter(0x208)) = q(u, 32768); at<int>(self, csp::inPlotter(0x20c)) = q(v, 32768);
        at<int>(self, csp::inPlotter(0x210)) = q(du, 16384); at<int>(self, csp::inPlotter(0x214)) = q(dv, 16384);
        at<int>(self, csp::inPlotter(0x218)) = q(u - dv / 2, 32768); at<int>(self, csp::inPlotter(0x21c)) = q(v + du / 2, 32768);
        at<int>(self, csp::inPlotter(0x220)) = q(du, 16384); at<int>(self, csp::inPlotter(0x224)) = q(dv, 16384);
    }
};

static bool verify(const Case& c, RowFn original, std::mt19937& rng) {
    long pixels = 0;
    const auto unit = [&] { return (rng() % 100001) / 100000.0; };
    for (int round = 0; round < 20000; ++round) {
        const int w = 1 + rng() % 256;
        Rig r(w, 1 + rng() % 40, 1 + rng() % 40, rng);
        at<unsigned>(r.self, csp::inPlotter(0x1e0)) = rng() % 4 ? 0x8000 : rng() % 0x8001;
        at<unsigned>(r.self, csp::inPlotter(0x1e4)) = rng() % 3 ? rng() % 0x8001 : 0x8000;
        at<int>(r.self, csp::inPlotter(0x1dc)) = c.image && !c.full ? 0 : rng() % 2;
        if (c.full) r.dress(-1, rng() % 2, rng);
        at<int>(r.self, csp::inPlotter(0x2a0)) = rng() % 2;
        at<int>(r.self, csp::inPlotter(0x22c)) = rng() % 2;
        at<int>(r.self, csp::inPlotter(0x230)) = rng() % 2;
        r.shape(10 + unit() * 400, unit() * w, unit() * 40, unit() * 6.3, 1 + unit() * 5);
        r.line(unit() * 60 - 10, unit() * 60 - 10, unit() * 2 - 1, unit() * 2 - 1);
        for (auto& v : r.dst) v = rng() % 3 ? rng() % 0x8001 : rng() % 2 ? 0 : 0x8000;
        for (auto& v : r.floor) v = rng() % 0x8001;
        const int left = int(rng() % 50) - 10, y = int(rng() % 50);
        const unsigned op = rng() % 3 ? rng() % 0x8001 : 0x8000;
        const auto before = r.dst;
        const std::vector<char> self0(r.self, r.self + sizeof r.self), tip0(r.tip, r.tip + sizeof r.tip);
        original(r.self, left, left + w - 1, y, op);
        const auto expected = r.dst;
        const std::vector<char> self1(r.self, r.self + sizeof r.self), tip1(r.tip, r.tip + sizeof r.tip);
        std::copy(before.begin(), before.end(), r.dst.begin());
        memcpy(r.self, self0.data(), sizeof r.self);
        memcpy(r.tip, tip0.data(), sizeof r.tip);
        c.ours(r.self, left, left + w - 1, y, op);
        const bool same = expected == r.dst, state = !memcmp(r.self, self1.data(), sizeof r.self) && !memcmp(r.tip, tip1.data(), sizeof r.tip);
        if (!same || !state) {
            printf("%-20s DIFFERS in round %d (pixels %s, state %s)\n", c.name, round, same ? "same" : "differ", state ? "same" : "differ");
            return false;
        }
        pixels += w;
    }
    printf("%-20s identical over %ld random pixels, 20000 rows\n", c.name, pixels);
    return true;
}

// One 1000 px dab, row by row in 256 px tiles like CSP does.
static double dabMs(const Case& c, RowFn f, bool painted, std::mt19937& rng) {
    constexpr int D = 1000, tile = 256;
    Rig r(D, 600, 600, rng);
    at<unsigned>(r.self, csp::inPlotter(0x1e0)) = 0x8000;
    at<unsigned>(r.self, csp::inPlotter(0x1e4)) = 0x4000;
    if (c.full) r.dress(1, false, rng);
    std::vector<uint16_t> layer(size_t(D) * D, painted ? 0x8000 : 0);
    std::vector<double> t;
    for (int run = 0; run < 9; ++run) {
        r.shape(D, D / 2.0, D / 2.0, 0.5, 1.5);
        std::fill(layer.begin(), layer.end(), painted ? 0x8000 : 0);
        const double t0 = nowMs();
        for (int y = 0; y < D; ++y)
            for (int x = 0; x < D; x += tile) {
                r.point(layer.data() + size_t(y) * D + x, nullptr);
                r.line(x * 0.6, y * 0.6, 0.6, 0.001);
                f(r.self, x, std::min(x + tile, D) - 1, y, 0x4000);
            }
        t.push_back(nowMs() - t0);
    }
    std::nth_element(t.begin(), t.begin() + 4, t.end());
    return t[4];
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_tips <thin arm64 CSP binary>\n"), 2;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    char* image = loadImage(argv[1]);
    std::mt19937 rng(20261224);
    bool ok = true;
    const auto original = [&](const Case& c) { return reinterpret_cast<RowFn>(image + (c.original - kBase)); };
    for (const Case& c : kCases) ok &= verify(c, original(c), rng);
    printf("\n%-20s %-10s %8s %8s %8s\n", "1000 px dab", "canvas", "CSP ms", "ours ms", "speedup");
    for (const Case& c : kCases)
        for (const bool painted : {false, true}) {
            const double a = dabMs(c, original(c), painted, rng), b = dabMs(c, c.ours, painted, rng);
            printf("%-20s %-10s %8.2f %8.2f %7.1fx\n", c.name, painted ? "painted" : "empty", a, b, a / b);
        }
    return ok ? 0 : 1;
}
