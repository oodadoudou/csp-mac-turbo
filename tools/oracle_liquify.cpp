// Liquify on tiled surfaces with random holes: CSP's compiled code versus ours. Usage: oracle_liquify <thin arm64 CSP binary>
#include <dlfcn.h>
#include <mach-o/nlist.h>

#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/cursor.h"
#include "../src/liquify.h"
#include "image.h"

using namespace turbo;
using csp::at;

// A tiled surface as CSP's code sees it, and an iterator over it.
struct Surface {
    static constexpr int kFields = 0x140;
    alignas(16) char raw[kFields]{}, it[0x138]{};
    int w, h, tile, alphaBytes, colourBytes, columns;
    std::vector<std::vector<uint8_t>> tiles;  // empty: not there

    Surface(int width, int height, int side, int alpha, int colour, int flags, int holes, std::mt19937& rng) : w(width), h(height), tile(side), alphaBytes(alpha), colourBytes(colour), columns((width - 1) / side + 1) {
        at<int>(raw, 0x68) = w, at<int>(raw, 0x6c) = h;
        at<int>(raw, 0xe0) = 1, at<int>(raw, 0xa4) = alpha == 1 ? 1 : alpha, at<uint32_t>(raw, 0xe4) = rng() % 2 ? uint32_t(rng()) : 0;
        tiles.resize(size_t(columns) * ((height - 1) / side + 1));
        for (auto& t : tiles) {
            if (holes && int(rng() % 10) < holes) continue;
            t.resize(size_t(side) * side * (alpha + colour));
            for (size_t i = 0; i + 4 <= t.size(); i += 4) {
                const uint32_t v = rng();
                memcpy(&t[i], &v, 4);
            }
            for (int i = 0; alpha == 1 && i < side * side; ++i) if (const uint32_t v = rng() % 6; v < 2) t[size_t(i)] = v ? 0 : 255;
        }
        at<void*>(it, 0x8) = this;  // for seek(); its first bytes are the fields
        at<int>(it, 0x10) = 0, at<int>(it, 0x14) = 1;
        at<csp::Rect>(it, 0x28) = {0, 0, w, h};
        at<int>(it, 0x80) = flags;
        at<int>(it, 0x94) = colour, at<int>(it, 0x98) = side * colour, at<int>(it, 0x9c) = alpha, at<int>(it, 0xa0) = side * alpha;
        at<int>(it, 0xa8) = at<int>(it, 0xac) = side;
    }
    Surface(const Surface& o) : w(o.w), h(o.h), tile(o.tile), alphaBytes(o.alphaBytes), colourBytes(o.colourBytes), columns(o.columns), tiles(o.tiles) {
        memcpy(raw, o.raw, sizeof raw), memcpy(it, o.it, sizeof it), at<void*>(it, 0x8) = this;
    }
    void displace(int most, std::mt19937& rng) {
        for (auto& t : tiles)
            for (size_t i = 0; i + 3 < t.size(); i += 4) {
                const int32_t v = rng() % 200 == 0 ? int32_t(rng()) / 2 : rng() % 4 == 0 ? 0 : int32_t(rng() % unsigned(2 * most + 1)) - most;
                memcpy(&t[i], &v, 4);
            }
    }
};

static void seekSurface(void* it, int x, int y) {
    auto* s = at<Surface*>(it, 0x8);
    at<int>(it, 0x40) = x, at<int>(it, 0x44) = y;
    auto& rect = at<csp::Rect>(it, 0x70);
    if (!rect.contains(x, y)) {
        for (int o : {0x50, 0x58, 0x60}) at<void*>(it, o) = nullptr;
        if (!csp::locked(it).contains(x, y)) return void(rect = {});
        const int c = x / s->tile, r = y / s->tile;
        rect = {c * s->tile, r * s->tile, std::min((c + 1) * s->tile, s->w), std::min((r + 1) * s->tile, s->h)};
        auto& t = s->tiles[size_t(r * s->columns + c)];
        at<void*>(it, 0x50) = t.empty() ? nullptr : t.data();
    }
    auto* base = at<uint8_t*>(it, 0x50);
    const long dx = x - rect.left, dy = y - rect.top;
    at<void*>(it, 0x58) = base ? base + dx * s->alphaBytes + dy * s->tile * s->alphaBytes : nullptr;
    at<void*>(it, 0x60) = base ? base + long(s->tile) * s->tile * s->alphaBytes + dx * s->colourBytes + dy * s->tile * s->colourBytes : nullptr;
}
static bool tileExists(Surface* s, int x, int y) { return x >= 0 && y >= 0 && x < s->w && y < s->h && !s->tiles[size_t(y / s->tile * s->columns + x / s->tile)].empty(); }
static void endSurface(void*) {}

static void jump(char* image, uint64_t from, void* to) {
    const uint32_t code[] = {0x58000050, 0xd61f0200};  // ldr x16, +8; br x16
    memcpy(image + (from - kBase), code, 8), memcpy(image + (from - kBase) + 8, &to, 8);
}
// Points CSP's imports at this process, as the system's loader would.
static void bindImports(char* image, const char* path) {
    FILE* f = fopen(path, "rb");
    fseek(f, 0, SEEK_END);
    std::vector<char> file(size_t(ftell(f)));
    rewind(f);
    if (fread(file.data(), 1, file.size(), f) != file.size()) exit(1);
    fclose(f);
    const auto* mh = reinterpret_cast<mach_header_64*>(file.data());
    const symtab_command* names = nullptr;
    const dysymtab_command* order = nullptr;
    const auto commands = [&](auto body) {
        const char* lc = file.data() + sizeof *mh;
        for (uint32_t i = 0; i < mh->ncmds; ++i, lc += reinterpret_cast<const load_command*>(lc)->cmdsize) body(lc);
    };
    commands([&](const char* lc) {
        const uint32_t cmd = reinterpret_cast<const load_command*>(lc)->cmd;
        if (cmd == LC_SYMTAB) names = reinterpret_cast<const symtab_command*>(lc);
        if (cmd == LC_DYSYMTAB) order = reinterpret_cast<const dysymtab_command*>(lc);
    });
    const auto* index = reinterpret_cast<const uint32_t*>(file.data() + order->indirectsymoff);
    const auto* symbols = reinterpret_cast<const nlist_64*>(file.data() + names->symoff);
    commands([&](const char* lc) {
        const auto* segment = reinterpret_cast<const segment_command_64*>(lc);
        if (segment->cmd != LC_SEGMENT_64) return;
        const auto* s = reinterpret_cast<const section_64*>(segment + 1);
        for (uint32_t i = 0; i < segment->nsects; ++i, ++s) {
            const uint32_t type = s->flags & SECTION_TYPE;
            if (type != S_NON_LAZY_SYMBOL_POINTERS && type != S_LAZY_SYMBOL_POINTERS) continue;
            for (uint64_t k = 0; k < s->size / 8; ++k) {
                const uint32_t symbol = index[s->reserved1 + k];
                if (symbol & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                const char* name = file.data() + names->stroff + symbols[symbol].n_un.n_strx;
                if (void* p = dlsym(RTLD_DEFAULT, name + 1)) reinterpret_cast<void**>(image + (s->addr - kBase))[k] = p;
            }
        }
    });
}
// CSP's test for a tile is the second function that the smooth field calls.
static uint64_t secondCall(char* image, uint64_t function) {
    for (uint64_t at = function, seen = 0; at < function + 0x100; at += 4) {
        const uint32_t word = *reinterpret_cast<uint32_t*>(image + (at - kBase));
        if (word >> 26 == 0x25 && ++seen == 2) return at + uint64_t(int64_t(int32_t(word << 6)) >> 4);
    }
    exit(1);
}

struct FieldRound {
    Surface to, dab, from, selection;
    char self[0x200]{};
    csp::Rect area, source;
    int shrink, grow;
    uint64_t offset;
    void run(WarpFieldFn f) { f(self, to.it, dab.it, from.it, selection.it, &area, &source, shrink, grow, offset); }
};
struct ImageRound {
    Surface to, field, from;
    csp::Rect area;
    void run(WarpImageFn f) {
        seekSurface(to.it, area.left, area.top), seekSurface(field.it, area.left, area.top);
        f(to.it, field.it, from.it, &area);
    }
};

static csp::Rect within(int w, int h, int side, std::mt19937& rng) {
    const int c = int(rng() % unsigned((w - 1) / side + 1)) * side, r = int(rng() % unsigned((h - 1) / side + 1)) * side, wide = std::min(side, w - c), high = std::min(side, h - r);
    if (rng() % 3 == 0) return {c, r, c + wide, r + high};
    const int x = int(rng() % unsigned(wide)), y = int(rng() % unsigned(high));
    return {c + x, r + y, c + x + 1 + int(rng() % unsigned(wide - x)), r + y + 1 + int(rng() % unsigned(high - y))};
}

static FieldRound fieldRound(std::mt19937& rng) {
    const int kSides[] = {64, 128, 256};
    const int side = kSides[rng() % 3], w = 1 + int(rng() % 300), h = 1 + int(rng() % 300), way = int(rng() % 3), times = 2 + int(rng() % 3) * (1 + int(rng() % 2));
    const int shrink = way == 1 ? times : 1, grow = way == 2 ? times : 1;
    const int holes = rng() % 2 ? 0 : 1 + int(rng() % 4), most = rng() % 2 ? 900 : 60000;
    const Surface to(w, h, side, 0, 8, 0, 0, rng);
    Surface dab(way == 1 ? w * shrink : (w - 1) / grow + 1, way == 1 ? h * shrink : (h - 1) / grow + 1, side, 0, 8, 0, holes, rng), from(w, h, side, 0, 8, 0, holes, rng);
    dab.displace(most / grow, rng), from.displace(most, rng);
    FieldRound r{to, dab, from, Surface(w, h, side, 1, 0, 0, holes, rng), {}, {}, {}, shrink, grow, 0};
    const auto whole = [&](csp::Rect s) { return grow > 1 ? csp::Rect{s.left * grow, s.top * grow, std::min(s.right * grow, w), std::min(s.bottom * grow, h)} : s; };
    do {
        r.area = within(w, h, side, rng);
        if (grow > 1) r.source = {r.area.left / grow, r.area.top / grow, (r.area.right - 1) / grow + 1, (r.area.bottom - 1) / grow + 1}, r.area = whole(r.source);
        else r.source = {r.area.left * shrink, r.area.top * shrink, r.area.right * shrink, r.area.bottom * shrink};
    } while (r.area.left / side != (r.area.right - 1) / side || r.area.top / side != (r.area.bottom - 1) / side || r.source.left / side != (r.source.right - 1) / side || r.source.top / side != (r.source.bottom - 1) / side);
    if (rng() % 2) at<void*>(r.self, 0xa8) = r.self;
    if (rng() % 5 == 0) at<int>(r.self, 0x10c) = 1;
    return r;
}

static bool same(const Surface& a, const Surface& b) { return a.tiles == b.tiles; }

template <class Round>
static bool agree(const char* name, const Round& start, void (*csp)(Round&), void (*ours)(Round&), int round) {
    Round a = start, b = start;
    csp(a), ours(b);
    if (same(a.to, b.to)) return true;
    printf("%-18s DIFFERS in round %d\n", name, round);
    return false;
}

int main(int argc, char** argv) {
    if (argc < 2) return fprintf(stderr, "usage: oracle_liquify <thin arm64 CSP binary>\n"), 2;
    if (!address::warpFieldSmooth || !address::surfaceEmpty) return printf("liquify            not redirected in this version\n"), 0;
    char* image = loadImage(argv[1]);
    csp::g_image = image;
    bindImports(image, argv[1]);
    const uint64_t exists = secondCall(image, address::warpFieldSmooth);
    const std::pair<uint64_t, void*> replaced[] = {{address::iteratorSeek, reinterpret_cast<void*>(seekSurface)}, {address::iteratorEnd, reinterpret_cast<void*>(endSurface)}, {exists, reinterpret_cast<void*>(tileExists)}};
    for (const auto& [from, to] : replaced) {
        char* page = image + ((from - kBase) & ~0x3fffull);
        mprotect(page, 0x8000, PROT_READ | PROT_WRITE);
        jump(image, from, to);
        mprotect(page, 0x8000, PROT_READ | PROT_EXEC);
        sys_icache_invalidate(page, 0x8000);
    }
    g_cspWarpFieldNearest = csp::function<WarpFieldFn>(address::warpFieldNearest), g_cspWarpFieldSmooth = csp::function<WarpFieldFn>(address::warpFieldSmooth);
    g_cspWarpImageNearest = csp::function<WarpImageFn>(address::warpImageNearest), g_cspWarpImageSmooth = csp::function<WarpImageFn>(address::warpImageSmooth);
    std::mt19937 rng(20261227);
    constexpr int kRounds = 1500;
    for (int i = 0; i < kRounds; ++i) {
        const FieldRound f = fieldRound(rng);
        if (!agree<FieldRound>("field, smooth", f, [](FieldRound& r) { r.run(g_cspWarpFieldSmooth); }, [](FieldRound& r) { r.run(warpFieldSmooth); }, i)) return 1;
        if (!agree<FieldRound>("field, nearest", f, [](FieldRound& r) { r.run(g_cspWarpFieldNearest); }, [](FieldRound& r) { r.run(warpFieldNearest); }, i)) return 1;
        const int side = rng() % 2 ? 128 : 256, w = 1 + int(rng() % 300), h = 1 + int(rng() % 300), kind = int(rng() % 4), holes = rng() % 2 ? 0 : 1 + int(rng() % 4);
        const int alpha = 1, colour = kind == 0 ? 1 : kind == 1 ? 0 : 4, flags = kind == 2 ? 0 : kind == 3 ? 0x20 : 0x10;
        Surface to(w, h, side, alpha, colour, flags, 0, rng), field(w, h, side, 0, 8, 0, 0, rng), from(w, h, side, alpha, colour, flags, holes, rng);
        field.displace(rng() % 2 ? 900 : 60000, rng);
        const ImageRound m{to, field, from, within(w, h, side, rng)};
        if (!agree<ImageRound>("image, smooth", m, [](ImageRound& r) { r.run(g_cspWarpImageSmooth); }, [](ImageRound& r) { r.run(warpImageSmooth); }, i)) return 1;
        if (!agree<ImageRound>("image, nearest", m, [](ImageRound& r) { r.run(g_cspWarpImageNearest); }, [](ImageRound& r) { r.run(warpImageNearest); }, i)) return 1;
    }
    printf("liquify            identical over %d pictures, 4 kinds each\n", kRounds);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    Surface to(1024, 1024, 256, 0, 8, 0, 0, rng), dab(to), from(to), picture(1024, 1024, 256, 1, 4, 0x20, 0, rng), out(picture);
    dab.displace(9000, rng), from.displace(9000, rng);
    FieldRound f{to, dab, from, picture, {}, {256, 256, 512, 512}, {256, 256, 512, 512}, 1, 1, 0};
    ImageRound m{out, from, picture, {256, 256, 512, 512}};
    const auto best = [](auto body) { double b = 1e9; for (int i = 0; i < 30; ++i) { const double t = nowMs(); body(); b = std::min(b, nowMs() - t); } return b; };
    printf("%-18s %12s %12s\n", "one tile", "CSP", "ours, shared");
    printf("%-18s %9.2f ms %9.3f ms\n", "field, smooth", best([&] { f.run(g_cspWarpFieldSmooth); }), best([&] { f.run(warpFieldSmooth); }));
    printf("%-18s %9.2f ms %9.3f ms\n", "field, nearest", best([&] { f.run(g_cspWarpFieldNearest); }), best([&] { f.run(warpFieldNearest); }));
    printf("%-18s %9.2f ms %9.3f ms\n", "image, smooth", best([&] { m.run(g_cspWarpImageSmooth); }), best([&] { m.run(warpImageSmooth); }));
    printf("%-18s %9.2f ms %9.3f ms\n", "image, nearest", best([&] { m.run(g_cspWarpImageNearest); }), best([&] { m.run(warpImageNearest); }));
    return 0;
}
