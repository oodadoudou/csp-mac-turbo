// Runs CSP's own compiled kernels (loaded from the user's installed binary) next to our replacements:
// bit-exactness first, then speed. Usage: oracle <thin arm64 CSP binary>
#include <fcntl.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/loader.h>
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "../src/csp_layout.h"
#include "../src/kernels.h"
#include "image.h"

using namespace turbo;
struct Surface {
    int w, h, bpp0, bpp1, pitch0, pitch1;
    std::vector<uint8_t> p0, p1;
    alignas(16) char block[0x140]{};
    Surface(int w, int h, int b0, int b1) : w(w), h(h), bpp0(b0), bpp1(b1), pitch0(w * b0 + 32), pitch1(w * b1 + 64),
        p0(size_t(pitch0) * h), p1(size_t(pitch1) * h) { bind(); }
    Surface(const Surface& o) : w(o.w), h(o.h), bpp0(o.bpp0), bpp1(o.bpp1), pitch0(o.pitch0), pitch1(o.pitch1), p0(o.p0), p1(o.p1) { bind(); }
    void bind() {
        csp::at<uint8_t*>(block, 0x58) = p0.data();
        csp::at<uint8_t*>(block, 0x60) = p1.empty() ? nullptr : p1.data();
        csp::at<int>(block, 0x98) = pitch1;
        csp::at<int>(block, 0xa0) = pitch0;
    }
};

struct Case {
    const char* name;
    uint64_t original;
    csp::KernelFn ours;
};
static const Case kCases[] = {
    {"normal, opacity 100%", address::compositeNormalOpaque, compositeNormalOpaque},
    {"normal, opacity <100%", address::compositeNormal, compositeNormal},
};

enum Fill { kRandom, kSoftDab, kHardDab };

static void fillMask(Surface& s, Fill f, std::mt19937& rng) {
    for (int y = 0; y < s.h; ++y) {
        auto* r = reinterpret_cast<uint16_t*>(s.p0.data() + long(y) * s.pitch0);
        for (int x = 0; x < s.w; ++x) {
            const double d = hypot(x - s.w / 2.0, y - s.h / 2.0) / (s.w / 2.0);
            if (f == kRandom) { const auto k = rng() % 8; r[x] = k == 0 ? 0 : k == 1 ? 0x8000 : k == 2 ? rng() % 4 : rng() % 0x8001; }
            if (f == kSoftDab) r[x] = d >= 1 ? 0 : uint16_t(32768 * (1 - d * d) * (1 - d * d));
            if (f == kHardDab) r[x] = d >= 1 ? 0 : 0x8000;
        }
    }
}

static void fillPixels(Surface& s, std::mt19937& rng, bool opaque) {
    for (auto& v : s.p0) { const auto k = rng() % 4; v = opaque || k == 1 ? 255 : k == 0 ? 0 : uint8_t(rng()); }
    for (auto& v : s.p1) v = uint8_t(rng());
}

struct Scene {
    Surface mask, bak, dst;
    alignas(16) char self[0x300]{};
    Scene(int w, int h) : mask(w, h, 2, 0), bak(w, h, 1, 4), dst(w, h, 1, 4) {}
    void bind(bool withBackup, uint32_t opacity, uint32_t rgb) {
        csp::at<void*>(self, 0x60) = dst.block;
        csp::at<void*>(self, 0x78) = withBackup ? bak.block : nullptr;
        csp::at<void*>(self, 0x160) = mask.block;
        csp::at<uint32_t>(self, 0x1a0) = 1;
        csp::at<uint32_t>(self, 0x1a4) = opacity;
        csp::at<uint32_t>(self, csp::inCompositor(0x1c8)) = rgb >> 16 & 255;
        csp::at<uint32_t>(self, csp::inCompositor(0x1cc)) = rgb >> 8 & 255;
        csp::at<uint32_t>(self, csp::inCompositor(0x1d0)) = rgb & 255;
    }
    void run(csp::KernelFn f) { f(self, 0, uint64_t(uint32_t(mask.h)) << 32 | uint32_t(mask.w)); }
};

static bool verify(const Case& c, csp::KernelFn original, std::mt19937& rng) {
    long pixels = 0;
    for (int round = 0; round < 600; ++round) {
        const int w = 1 + rng() % 100, h = 1 + rng() % 40;
        Scene s(w, h);
        fillMask(s.mask, kRandom, rng);
        fillPixels(s.bak, rng, false);
        fillPixels(s.dst, rng, false);
        const uint32_t rgb = rng() & 0xffffff;
        if (round % 3 == 0)  // pixels that already show the brush colour take CSP's early-out
            for (size_t i = 0; i + 4 <= s.dst.p1.size(); i += 4)
                if (rng() % 2) { s.dst.p1[i] = rgb & 255; s.dst.p1[i + 1] = rgb >> 8 & 255; s.dst.p1[i + 2] = rgb >> 16 & 255; }
        const uint32_t opacity = c.ours == compositeNormalOpaque ? 0x8000 : rng() % 5 == 0 ? rng() % 40 : rng() % 0x8001;
        s.bind(round % 4 != 0, opacity, rgb);
        const Surface before = s.dst;
        s.run(original);
        const auto a = s.dst.p0, b = s.dst.p1;
        s.dst.p0 = before.p0; s.dst.p1 = before.p1;
        s.dst.bind();
        s.run(c.ours);
        if (a != s.dst.p0 || b != s.dst.p1) {
            for (size_t i = 0; i < a.size(); ++i) if (a[i] != s.dst.p0[i]) { printf("  alpha diff round %d byte %zu: csp %d ours %d\n", round, i, a[i], s.dst.p0[i]); break; }
            for (size_t i = 0; i < b.size(); ++i) if (b[i] != s.dst.p1[i]) { printf("  colour diff round %d byte %zu: csp %d ours %d\n", round, i, b[i], s.dst.p1[i]); break; }
            return false;
        }
        pixels += long(w) * h;
    }
    printf("%-24s identical over %ld random pixels, 600 cases\n", c.name, pixels);
    return true;
}

static double timeMs(Scene& s, csp::KernelFn f) {
    std::vector<double> t;
    const auto a = s.dst.p0, c = s.dst.p1;
    for (int i = 0; i < 25; ++i) {
        std::copy(a.begin(), a.end(), s.dst.p0.begin());
        std::copy(c.begin(), c.end(), s.dst.p1.begin());
        const double t0 = nowMs();
        s.run(f);
        t.push_back(nowMs() - t0);
    }
    std::copy(a.begin(), a.end(), s.dst.p0.begin());
    std::copy(c.begin(), c.end(), s.dst.p1.begin());
    std::nth_element(t.begin(), t.begin() + t.size() / 2, t.end());
    return t[t.size() / 2];
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle <thin arm64 CSP binary>\n"), 2;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    char* image = loadImage(argv[1]);
    std::mt19937 rng(20261224);
    bool ok = true;
    for (const Case& c : kCases) ok &= verify(c, reinterpret_cast<csp::KernelFn>(image + (c.original - kBase)), rng);
    printf("\n%-24s %-10s %-8s %10s %10s %8s\n", "kernel, 1000x1000 px", "stroke", "canvas", "CSP ms", "ours ms", "speedup");
    for (const Case& c : kCases)
        for (const Fill f : {kSoftDab, kHardDab})
            for (const bool opaque : {true, false}) {
                Scene s(1000, 1000);
                fillMask(s.mask, f, rng);
                fillPixels(s.bak, rng, opaque);
                fillPixels(s.dst, rng, opaque);
                s.bind(true, c.ours == compositeNormalOpaque ? 0x8000 : 0x6000, 0x3366cc);
                const double a = timeMs(s, reinterpret_cast<csp::KernelFn>(image + (c.original - kBase))), b = timeMs(s, c.ours);
                printf("%-24s %-10s %-8s %10.2f %10.2f %7.1fx\n", c.name, f == kSoftDab ? "soft" : "hard", opaque ? "opaque" : "mixed", a, b, a / b);
            }
    return ok ? 0 : 1;
}
