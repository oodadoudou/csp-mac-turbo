// Texture, watercolour edge and the general compositing kernels against CSP's own code.
// CSP's tiled surfaces are replaced by a small stand-in, so its own search code runs unchanged.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "../src/csp_layout.h"
#include "../src/edge.h"
#include "../src/paint.h"
#include "../src/texture.h"
#include "../src/tip_tiles.h"
#include "image.h"
#include "texture_settings.h"

using namespace turbo;
using csp::at;
static std::mt19937 rng(7);
static uint32_t pick(uint32_t n) { return rng() % n; }

// ---- stand-in for a tiled surface: iterator + the grid object it points to ----
struct Tiled {
    int w, h, tile, bpp;
    std::vector<uint8_t> data;
    alignas(16) char iterator[0x140]{};
    alignas(16) char grid[0x140]{};
    Tiled(int w, int h, int tile, int bpp) : w(w), h(h), tile(tile), bpp(bpp), data(size_t(w) * h * bpp) {
        at<void*>(iterator, 0x8) = grid;
        at<Tiled*>(grid, 0x138) = this;  // copies of the iterator keep the surface
        at<int>(iterator, 0xa8) = at<int>(iterator, 0xac) = tile;
        const int across = (w + tile - 1) / tile;
        at<int>(grid, 0x68) = w;
        at<int>(grid, 0x6c) = h;
        at<int>(grid, 0x98) = across;
        at<int>(grid, 0xc8) = at<int>(grid, 0xcc) = tile;
        at<int>(grid, 0xd0) = at<int>(grid, 0xd4) = __builtin_ctz(unsigned(tile));
        at<int>(iterator, 0x9c) = bpp;
        at<int>(iterator, 0xa0) = w * bpp;
        lock({0, 0, w, h}, 0);
    }
    // Like CSP, makes only the tiles around the job readable.
    void lock(const csp::Rect& job, int reach) {
        const csp::Rect r = {(job.left - reach) & -tile, (job.top - reach) & -tile, (job.right + reach + tile - 1) & -tile, (job.bottom + reach + tile - 1) & -tile};
        at<csp::Rect>(iterator, 0x28) = r.within({0, 0, w, h});
    }
};

static long g_refused = 0;

extern "C" void standInSeek(void* it, int x, int y) {
    Tiled& t = *at<Tiled*>(at<void*>(it, 0x8), 0x138);
    if (x == -1 && y == -1) return;  // gives the tile back
    if (!csp::locked(it).contains(x, y)) {
        ++g_refused;
        at<csp::Rect>(it, 0x70) = {};
        at<uint8_t*>(it, 0x50) = at<uint8_t*>(it, 0x58) = nullptr;
        return;
    }
    const int left = x & -t.tile, top = y & -t.tile;
    at<csp::Rect>(it, 0x70) = {left, top, std::min(left + t.tile, t.w), std::min(top + t.tile, t.h)};
    at<uint8_t*>(it, 0x50) = t.data.data() + (size_t(top) * t.w + left) * t.bpp;
    at<uint8_t*>(it, 0x58) = t.data.data() + (size_t(y) * t.w + x) * t.bpp;
}

static void patchJump(char* image, uint64_t address, const void* target) {
    char* p = image + (address - kBase);
    char* page = reinterpret_cast<char*>(uintptr_t(p) & ~0x3fffull);
    std::vector<char> copy(page, page + 0x8000);
    const uint32_t code[2] = {0x58000050, 0xd61f0200};  // ldr x16, #8; br x16
    memcpy(copy.data() + (p - page), code, 8);
    memcpy(copy.data() + (p - page) + 8, &target, 8);
    mmap(page, 0x8000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANON, -1, 0);
    memcpy(page, copy.data(), copy.size());
    mprotect(page, 0x8000, PROT_READ | PROT_EXEC);
    sys_icache_invalidate(page, 0x8000);
}

// ---- texture ----
struct TextureScene {
    std::vector<uint8_t> pixels;
    Tiled tiles;
    alignas(16) char raw[0xa0]{};
    TextureScene(int w, int h) : pixels(size_t(w) * h), tiles(w, h, 32, 1) {
        for (auto& p : pixels) p = pick(6) == 0 ? (pick(2) ? 0 : 255) : uint8_t(rng());
        tiles.data = pixels;
        at<void*>(raw, 0x18) = tiles.iterator;
        at<int>(raw, 0x28) = pick(2);
        settings(int(pick(11)));
    }
    void settings(int mode) { randomTexture(raw, pixels.data(), tiles.w, tiles.h, mode, rng); }
};

static uint32_t coverage() { const auto k = pick(6); return k == 0 ? 0 : k == 1 ? 0x8000 : k == 2 ? pick(8) : pick(0x8001); }

static bool verifyTexture() {
    const auto csp = csp::function<int (*)(void*, int, int, int)>(address::texturePixel);
    long pixels = 0;
    for (int round = 0; round < 4000; ++round) {
        TextureScene t(1 + pick(200), 1 + pick(200));
        const int n = 1 + pick(300), x = int(pick(8000)) - 1000, y = int(pick(8000)) - 1000;
        std::vector<uint32_t> m(n), out(n);
        for (auto& v : m) v = coverage();
        textureRow(t.raw, x, y, n, m.data(), out.data());
        for (int i = 0; i < n; ++i) {
            const int want = csp(t.raw, int(m[i]), x + i, y);
            if (want != int(out[i])) return printf("  texture mode %d round %d: m %u csp %d ours %d\n", at<int>(t.raw, 0x48), round, m[i], want, out[i]), false;
        }
        pixels += n;
    }
    // pixel by pixel, as the compositor asks for a brush and its second brush
    for (int round = 0; round < 1000; ++round) {
        TextureScene first(1 + pick(200), 1 + pick(200)), second(1 + pick(200), 1 + pick(200));
        const TipTiles tiles(first.tiles.iterator);
        if (!tiles.usable()) return printf("  no tiles held\n"), false;  // the second is read through its iterator
        const TextureAhead ahead({at<int>(first.raw, 0x28) ? first.raw : nullptr, &tiles}, {});
        for (int row = 0; row < 3; ++row) {
            const int n = 1 + pick(200), x = int(pick(8000)) - 1000, y = int(pick(8000)) - 1000;
            for (int i = 0; i < n; ++i)
                for (TextureScene* t : {&first, &second}) {
                    const int m = int(coverage()), want = csp(t->raw, m, x + i, y), got = texturePixel(t->raw, m, x + i, y);
                    if (want != got) return printf("  texture ahead, mode %d round %d: csp %d ours %d\n", at<int>(t->raw, 0x48), round, want, got), false;
                }
            pixels += 2 * n;
        }
    }
    printf("%-24s identical over %ld pixels, 6000 settings\n", "texture", pixels);
    return true;
}

// ---- watercolour edge ----
struct EdgeScene {
    Tiled mask;
    alignas(16) char raw[0x170]{};
    EdgeScene(int w, int h, double radius, bool broad = false) : mask(w, h, 64, 2) {
        at<void*>(raw, 0x8) = mask.iterator;
        at<int>(raw, 0x18) = 1;
        at<double>(raw, 0x20) = radius;
        at<int>(raw, 0x28) = std::max(1, int(ceil(radius)) - int(pick(2)));  // CSP uses both
        const double peak = pick(1000) / 1000.0;
        at<double>(raw, 0x30) = peak / radius;
        at<double>(raw, 0x38) = peak;
        at<int>(raw, 0x40) = pick(3) ? pick(256) : 0;
        const int inset = pick(2) ? pick(5) : 0;
        at<csp::Rect>(raw, 0x44) = {inset, inset, w - inset, h - inset};
        auto* p = reinterpret_cast<uint16_t*>(mask.data.data());
        const int kind = broad ? 0 : pick(3);
        const double cx = broad ? w / 2 : pick(w), cy = broad ? h / 2 : pick(h), r = broad ? w / 2 - 60 : 5 + pick(w / 2);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double d = hypot(x - cx, y - cy) / r;
                p[y * w + x] = kind == 0 ? (d < 1 ? uint16_t(32768 * (1 - d * d)) : 0) : kind == 1 ? (pick(40) ? pick(0x8001) : 0) : d < 1 ? pick(300) + 0x7000 : 0;
            }
    }
    // What CSP does between compositing jobs. Our copies of its row caches must not leak either.
    void reset() {
        if (layout::edgeColumns) return void(at<uint64_t>(raw, 0xb0) = at<uint64_t>(raw, 0xe0) = 0);
        for (const int base : {0x88, 0xf0}) {
            at<int>(raw, base) = 0;
            for (int k = 0; k < 4; ++k) at<void*>(raw, base + 0x10 + k * 0x18) = at<void*>(raw, base + 8 + k * 0x18);
        }
        at<int>(raw, 0x158) = at<int>(raw, 0x15c) = at<int>(raw, 0x160) = 0;
    }
    ~EdgeScene() {
        if (layout::edgeColumns) {
            for (const int queue : {0x88, 0xb8}) {
                for (void** block = at<void**>(raw, queue + 0x8); block != at<void**>(raw, queue + 0x10); ++block) ::operator delete(*block);
                ::operator delete(at<void*>(raw, queue));
            }
            return;
        }
        for (const int base : {0x88, 0xf0})
            for (int k = 0; k < 4; ++k) ::operator delete(at<void*>(raw, base + 8 + k * 0x18));
    }
};

static bool verifyDistance() {
    long pixels = 0, found = 0;
    for (int round = 0; round < 400; ++round) {
        const int w = 20 + pick(300), h = 20 + pick(300);
        EdgeScene s(w, h, round % 3 == 0 ? 1.0 + pick(40) : 0.5 + (round % 4 ? pick(240) : pick(1000)) / 10.0);
        const int left = pick(w), top = pick(h);
        const csp::Rect job = {left, top, left + 1 + int(pick(w - left)), top + 1 + int(pick(h - top))};
        s.mask.lock(job, at<int>(s.raw, 0x28));
        struct Answer { int hit; double d; uint16_t strong; };
        const auto ask = [&](EdgeDistanceFn f, auto&& each) {
            s.reset();
            for (int y = job.top; y < job.bottom; ++y)
                for (int x = job.left; x < job.right; ++x) {
                    if (!reinterpret_cast<const uint16_t*>(s.mask.data.data())[y * w + x]) continue;
                    Answer a{0, 0, 0};
                    a.hit = f(s.raw, x, y, &a.d, &a.strong);
                    if (a.hit && a.d == at<double>(s.raw, 0x20)) a.hit = 0;  // no strength left
                    if (!a.hit) a.d = 0, a.strong = 0;
                    each(x, y, a);
                }
        };
        std::vector<Answer> csp;
        ask(g_cspEdgeDistance, [&](int, int, const Answer& a) { csp.push_back(a); });
        size_t i = 0;
        bool same = true;
        ask(edgeDistance, [&](int x, int y, const Answer& a) {
            const Answer& c = csp[i++];
            found += a.hit;
            if (same && (a.hit != c.hit || a.d != c.d || a.strong != c.strong)) {
                same = false;
                const csp::Rect b = at<csp::Rect>(s.raw, 0x44);
                printf("  distance round %d at %d,%d of %dx%d reach %d radius %.1f bounds %d,%d,%d,%d: csp %d %.3f %d ours %d %.3f %d\n", round, x, y, w, h, at<int>(s.raw, 0x28),
                       at<double>(s.raw, 0x20), b.left, b.top, b.right, b.bottom, c.hit, c.d, c.strong, a.hit, a.d, a.strong);
            }
        });
        if (!same) return false;
        pixels += long(i);
    }
    printf("%-24s identical over %ld pixels, %ld near an outline, %ld refused reads\n", "edge distance", pixels, found, g_refused);
    return g_refused == 0;
}

struct Surface {
    int w, h, bpp0, bpp1;
    std::vector<uint8_t> p0, p1;
    alignas(16) char block[0x140]{};
    Surface(int w, int h, int b0, int b1, int sample = 1) : w(w), h(h), bpp0(b0), bpp1(b1), p0(size_t(w) * h * b0), p1(size_t(w) * h * b1) {
        at<uint8_t*>(block, 0x58) = p0.data();
        at<uint8_t*>(block, 0x60) = p1.data();
        at<int>(block, 0x84) = sample;
        at<int>(block, 0x98) = w * b1;
        at<int>(block, 0xa0) = w * b0;
    }
    void noise(bool opaque) {
        for (auto& v : p0) { const auto k = pick(4); v = opaque || k == 1 ? 255 : k == 0 ? 0 : uint8_t(rng()); }
        for (auto& v : p1) v = uint8_t(rng());
    }
};

struct Kernel {
    const char* name;
    uint64_t address;
    PaintFn ours;
    bool colours;
};
static const Kernel kKernels[] = {{"normal, any effect", address::paintNormal, paintNormal, false},
                                  {"normal, colour per pixel", address::paintNormalColours, paintNormalColours, true},
                                  {"multiply", address::paintMultiply, paintMultiply, true}};

struct Scene {
    int x, y, w, h;
    EdgeScene edge;
    TextureScene texture;
    Surface mask, dst, bak, colours, selection;
    alignas(16) char self[0x300]{};
    Scene(const Kernel& k, int x, int y, int w, int h, double radius, bool everything)
        : x(x), y(y), w(w), h(h), edge(x + w + 40 + pick(60), y + h + (everything || pick(3) ? 100 : pick(20)), radius, everything), texture(64, 64), mask(w, h, 2, 0),
          dst(w, h, 1, 4), bak(w, h, 1, 4), colours(w, h, 1, pick(2) ? 4 : 8, 1), selection(w, h, 1, 0) {
        at<int>(colours.block, 0x84) = colours.bpp1 / 4;
        const bool opaque = everything || pick(3) == 0;
        dst.noise(opaque), bak.noise(opaque), colours.noise(false), selection.noise(false);
        const auto* from = reinterpret_cast<const uint16_t*>(edge.mask.data.data());
        for (int r = 0; r < h; ++r) memcpy(mask.p0.data() + size_t(r) * w * 2, from + size_t(y + r) * edge.mask.w + x, size_t(w) * 2);
        edge.mask.lock({x, y, x + w, y + h}, at<int>(edge.raw, 0x28));
        at<void*>(self, 0x8) = texture.raw;
        at<int>(self, 0x1ac) = everything || pick(2);
        const bool takesEdge = !layout::edgeApart || k.ours == paintMultiply;  // since 5.1 normal strokes with an edge have code of their own
        at<void*>(self, 0x38) = takesEdge && (everything || pick(2)) ? edge.raw : nullptr;
        at<void*>(self, 0x60) = dst.block;
        at<void*>(self, 0x78) = everything || pick(4) ? bak.block : nullptr;
        at<void*>(self, 0x150) = !everything && pick(2) ? selection.block : nullptr;
        at<void*>(self, 0x160) = mask.block;
        at<void*>(self, 0x168) = k.colours && (k.ours == paintNormalColours || (!everything && pick(3))) ? colours.block : nullptr;
        at<uint32_t>(self, 0x1a0) = everything || pick(4) != 0;
        at<uint32_t>(self, 0x1a4) = pick(3) ? pick(0x8001) : 0x8000;
        for (const int o : {0x1c8, 0x1cc, 0x1d0}) at<uint32_t>(self, csp::inCompositor(o)) = pick(256);
        if (everything) texture.settings(1), at<int>(texture.raw, 0x4c) = 512;
    }
    void run(PaintFn f) {
        edge.reset();
        f(self, uint64_t(uint32_t(y)) << 32 | uint32_t(x), uint64_t(uint32_t(y + h)) << 32 | uint32_t(x + w));
    }
};

static bool verifyKernel(const Kernel& k, PaintFn csp) {
    long pixels = 0;
    for (int round = 0; round < 500; ++round) {
        const bool large = round % 10 == 0;  // enough rows to be shared between threads
        Scene s(k, pick(70), pick(70), 1 + pick(large ? 256 : 130), 1 + pick(large ? 256 : 90), 0.5 + pick(240) / 10.0, false);
        const auto a0 = s.dst.p0, c0 = s.dst.p1;
        s.run(csp);
        const auto a1 = s.dst.p0, c1 = s.dst.p1;
        std::copy(a0.begin(), a0.end(), s.dst.p0.begin());
        std::copy(c0.begin(), c0.end(), s.dst.p1.begin());
        s.run(k.ours);
        for (size_t i = 0; i < a1.size(); ++i)
            if (a1[i] != s.dst.p0[i] || memcmp(&c1[i * 4], &s.dst.p1[i * 4], 4))
                return printf("  %s round %d pixel %zu,%zu of %dx%d: csp %d|%d,%d,%d ours %d|%d,%d,%d (texture %d edge %d writes %d radius %.1f)\n", k.name, round, i % s.w, i / s.w, s.w, s.h,
                              a1[i], c1[i * 4], c1[i * 4 + 1], c1[i * 4 + 2], s.dst.p0[i], s.dst.p1[i * 4], s.dst.p1[i * 4 + 1], s.dst.p1[i * 4 + 2],
                              at<int>(s.self, 0x1ac), at<void*>(s.self, 0x38) != nullptr, at<int>(s.self, 0x1a0), at<double>(s.edge.raw, 0x20)), false;
        pixels += long(s.w) * s.h;
    }
    printf("%-24s identical over %ld pixels, 500 scenes\n", k.name, pixels);
    return true;
}

static double median(Scene& s, PaintFn f, int rounds) {
    std::vector<double> t;
    for (int i = 0; i < rounds; ++i) {
        const double t0 = nowMs();
        s.run(f);
        t.push_back(nowMs() - t0);
    }
    std::sort(t.begin(), t.end());
    return t[t.size() / 2];
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_paint <thin arm64 CSP binary>\n"), 2;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    char* image = loadImage(argv[1]);
    csp::g_image = image;
    patchJump(image, address::iteratorSeek, reinterpret_cast<const void*>(&standInSeek));
    patchJump(image, address::iteratorEnd, reinterpret_cast<const void*>(+[](void*) {}));
    patchJump(image, address::freeMemory, reinterpret_cast<const void*>(static_cast<void (*)(void*)>(&::operator delete)));
    patchJump(image, address::getMemory, reinterpret_cast<const void*>(static_cast<void* (*)(size_t)>(&::operator new)));
    patchJump(image, address::copyMemory, reinterpret_cast<const void*>(&memcpy));
    g_cspEdgeDistance = csp::function<EdgeDistanceFn>(address::edgeDistance);
    g_cspPaint = {csp::function<PaintFn>(address::paintNormal), csp::function<PaintFn>(address::paintNormalColours), csp::function<PaintFn>(address::paintMultiply)};
    bool ok = verifyTexture();
    ok &= verifyDistance();
    for (const Kernel& k : kKernels) ok &= verifyKernel(k, csp::function<PaintFn>(k.address));
    printf("\n%-26s %10s %10s %8s\n", "256x256 tile, all effects", "CSP ms", "ours ms", "speedup");
    for (const Kernel& k : kKernels)
        for (const double radius : {4.0, 20.0}) {
            Scene s(k, 256, 256, 256, 256, radius, true);
            const double a = median(s, csp::function<PaintFn>(k.address), 9), b = median(s, k.ours, 31);
            printf("%-20s r=%-3.0f %10.2f %10.3f %7.1fx\n", k.name, radius, a, b, a / b);
        }
    return ok ? 0 : 1;
}
