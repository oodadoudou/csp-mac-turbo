#include "texture.h"

#include <algorithm>
#include <new>
#include <utility>

#include "csp_layout.h"
#include "tip_tiles.h"

namespace turbo {
namespace {

using csp::at;
constexpr int kOne = 0x8000;

struct Texture {
    void* raw;
    bool tiled() const { return at<int>(raw, 0x28) != 0; }
    void* tiles() const { return at<void*>(raw, 0x18); }
    const uint8_t* pixels() const { return at<const uint8_t*>(raw, 0x40); }
    int mode() const { return at<int>(raw, 0x48); }
    int density() const { return at<int>(raw, 0x4c); }  // 10-bit fraction
    int cap() const { return at<int>(raw, 0x50); }
    bool keepsPolarity() const { return at<int>(raw, 0x54) != 0; }
    int64_t sine() const { return at<int64_t>(raw, 0x58); }  // 32.32
    int64_t cosine() const { return at<int64_t>(raw, 0x60); }
    int offsetX() const { return at<int>(raw, 0x68); }
    int offsetY() const { return at<int>(raw, 0x6c); }
    int width() const { return at<int>(raw, 0x70); }
    int height() const { return at<int>(raw, 0x74); }
    int stride() const { return at<int>(raw, 0x78); }
    bool smooth() const { return at<int>(raw, 0x7c) != 0; }
    bool pivoted() const { return at<int>(raw, 0x80) != 0; }
    int pivot() const { return at<int>(raw, 0x84); }
    bool levels() const { return at<int>(raw, 0x88) != 0; }
};

// ---- sampling ----

struct Flat {
    const uint8_t* pixels;
    int stride;
    uint32_t operator()(int x, int y) { return pixels[long(stride) * y + x]; }
};

struct Tiled {
    void* iterator;
    csp::Tile tile{};
    uint32_t operator()(int x, int y) {
        if (!tile.rect.contains(x, y)) tile = csp::seek(iterator, x, y);
        if (!tile.pixels || !tile.rect.contains(x, y)) return 0;
        return tile.pixels[long(y - tile.rect.top) * tile.pitch + long(x - tile.rect.left) * tile.step];
    }
};

struct Held {
    const TipTiles* tiles;
    csp::Tile tile{};
    uint32_t operator()(int x, int y) {
        if (!tile.rect.contains(x, y)) tile = tiles->at(x, y).alpha;
        return tile.pixels ? tile.pixels[long(y - tile.rect.top) * tile.pitch + long(x - tile.rect.left) * tile.step] : 0;
    }
};

// Repeats a coordinate without dividing for every pixel: neighbours nearly always share the same period.
struct Repeat {
    int size, start = 0;
    int operator()(int v) {
        const int64_t inside = int64_t(v) - start;
        if (inside >= 0 && inside < size) return int(inside);
        int r = v % size;
        if (r < 0) r += size;
        start = v - r;
        return r;
    }
};

// Neither turned nor scaled: whole runs of a flat texture can be copied, and smoothing has nothing to mix.
bool copyRow(const Texture& t, int x, int y, int count, uint8_t* out) {
    if (t.sine() != 0 || t.cosine() != int64_t(1) << 32) return false;
    const int w = t.width();
    int column = Repeat{w}(int(int64_t(t.offsetX()) + x));
    const uint8_t* line = t.pixels() + long(t.stride()) * Repeat{t.height()}(int(int64_t(t.offsetY()) + y));
    while (count > 0) {
        const int run = std::min(count, w - column);
        out = std::copy_n(line + column, run, out);
        count -= run;
        column = 0;
    }
    return true;
}

template <class Fetch>
void sampleRow(const Texture& t, Fetch fetch, int x, int y, int count, uint8_t* out) {
    const uint64_t s = uint64_t(t.sine()), c = uint64_t(t.cosine());
    const uint64_t X = uint64_t(int64_t(t.offsetX()) + x), Y = uint64_t(int64_t(t.offsetY()) + y);
    uint64_t u = c * X - s * Y, v = s * X + c * Y;
    const int w = t.width(), h = t.height();
    Repeat column{w}, row{h};
    if (!t.smooth()) {
        for (int i = 0; i < count; ++i, u += c, v += s) out[i] = uint8_t(fetch(column(int(u >> 32)), row(int(v >> 32))));
        return;
    }
    for (int i = 0; i < count; ++i, u += c, v += s) {
        const int x0 = column(int(u >> 32)), y0 = row(int(v >> 32));
        const int x1 = x0 + 1 >= w ? 0 : x0 + 1, y1 = y0 + 1 >= h ? 0 : y0 + 1;
        const uint32_t fx = uint32_t(u) >> 24, fy = uint32_t(v) >> 24;
        const uint32_t top = (256 - fx) * fetch(x0, y0) + fx * fetch(x1, y0);
        const uint32_t bottom = (256 - fx) * fetch(x0, y1) + fx * fetch(x1, y1);
        out[i] = uint8_t((top * (256 - fy) + bottom * fy) >> 16);
    }
}

// ---- from sample to strength ----

int leveled(const Texture& t, int v) {
    if (!t.levels()) return v;
    const int low = at<int>(t.raw, 0x8c), high = at<int>(t.raw, 0x90);
    const int first = at<int>(t.raw, 0x94), last = at<int>(t.raw, 0x98), slope = at<int>(t.raw, 0x9c);
    if (v - low <= 0) return first;
    if (v >= high) return last;
    return std::min(first + (int(uint32_t(slope) * uint32_t(v - low)) >> 15), last);
}

int strength(const Texture& t, int sample) {
    const int s = t.keepsPolarity() ? sample : 255 - sample;
    const int v = leveled(t, (s * 257 + 1) >> 1);
    if (t.mode() == 9) return v;
    const auto scaled = [&](int x) { return int(uint32_t(x) * uint32_t(t.density())) >> 10; };
    if (!t.pivoted()) return scaled(v);
    return std::max(0, std::min(kOne, t.pivot() + scaled(v - t.pivot())));
}

// ---- texture modes ----

struct Mode {
    int64_t density, cap;
    int pivot;
    bool pivoted;
    int64_t capped(int64_t v) const { return pivoted ? int(uint64_t(cap * v) >> 15) : v; }
};

inline int product(int v, int m) { return int(uint64_t(uint32_t(v)) * uint64_t(int64_t(m)) >> 15); }

template <int Kind>
inline int combine(const Mode& k, int t, int m) {
    if constexpr (Kind == 0) return product((k.pivoted ? k.pivot : 0x4000) - t + kOne, m);
    if constexpr (Kind == 1) return product(kOne - t, m);
    if constexpr (Kind == 2) return m - int(k.capped(t));
    if constexpr (Kind == 3) return std::min(int(k.capped(kOne - t)), m);
    if constexpr (Kind == 4) {
        if (!k.pivoted) return (int(uint32_t(k.density + 0x400) * uint32_t(m)) >> 10) - t;
        return int(uint64_t((int64_t(m) - 0x4000) * k.density) >> 10) + 0x4000 - int(k.capped(t));
    }
    if constexpr (Kind == 5) {
        const uint64_t v = uint32_t(kOne - t), w = uint64_t(int64_t(m));
        if (m >= 0x4000) return int((v + w - uint32_t((v * w + 0x4000) >> 15)) * 2 - kOne);
        return int(int64_t(v * w * 2 + 0x4000) >> 15);
    }
    if constexpr (Kind == 6) {
        if (t < m) return kOne;
        return t < 1 ? 0 : int(int64_t(m) * kOne / t);
    }
    if constexpr (Kind == 7) {
        const int rest = kOne - t;
        if (uint32_t(rest + m) < uint32_t(kOne)) return 0;
        if (uint32_t(m) >> 15 || t == kOne) return kOne;
        return kOne - (0x40000000 - (m << 15)) / rest;
    }
    if constexpr (Kind == 8) return m * 2 - t;
    if constexpr (Kind == 9) {
        const int a = int(uint64_t(k.density * m) >> 10), b = int(uint64_t(k.cap * (kOne - t)) >> 15);
        return std::min(int(k.cap), a - b);
    }
    return m;
}

template <int Kind>
void combineRow(const Mode& k, const int* table, const uint8_t* sample, const uint32_t* m, uint32_t* out, int count) {
    for (int i = 0; i < count; ++i)
        out[i] = uint32_t(std::max(0, std::min(kOne, combine<Kind>(k, table[sample[i]], int(m[i])))));
}

template <int Kind>
int combineOne(const Mode& k, int t, int m) { return std::max(0, std::min(kOne, combine<Kind>(k, t, m))); }
using CombineOne = int (*)(const Mode&, int, int);
constexpr CombineOne kCombineOne[] = {combineOne<0>, combineOne<1>, combineOne<2>, combineOne<3>, combineOne<4>, combineOne<5>,
                                      combineOne<6>, combineOne<7>, combineOne<8>, combineOne<9>, combineOne<10>};
constexpr int kNoMode = 10;
int modeOf(const Texture& t) { return t.mode() >= 0 && t.mode() < kNoMode ? t.mode() : kNoMode; }
Mode settingsOf(const Texture& t) { return {t.density(), t.cap(), t.pivot(), t.pivoted()}; }

using CombineRow = void (*)(const Mode&, const int*, const uint8_t*, const uint32_t*, uint32_t*, int);
constexpr CombineRow kCombine[] = {combineRow<0>, combineRow<1>, combineRow<2>, combineRow<3>, combineRow<4>, combineRow<5>,
                                   combineRow<6>, combineRow<7>, combineRow<8>, combineRow<9>, combineRow<10>};

// The sample is a byte, so everything up to the mode is a table that only changes with the brush settings.
struct Table {
    int settings[12];
    bool filled = false;
    int value[256];

    const int* get(const Texture& t) {
        const int now[12] = {t.mode(), t.density(), at<int>(t.raw, 0x54), at<int>(t.raw, 0x80), t.pivot(), at<int>(t.raw, 0x88),
                             at<int>(t.raw, 0x8c), at<int>(t.raw, 0x90), at<int>(t.raw, 0x94), at<int>(t.raw, 0x98), at<int>(t.raw, 0x9c), 0};
        if (filled && std::equal(now, now + 12, settings)) return value;
        std::copy(now, now + 12, settings);
        for (int i = 0; i < 256; ++i) value[i] = strength(t, i);
        filled = true;
        return value;
    }
};
thread_local Table t_table;

// A stretch of texture that was fetched when its first pixel was asked for.
struct Stretch {
    static constexpr int kLength = 64;
    const TipTiles* tiles = nullptr;
    void* texture = nullptr;
    int x = 0, y = 0, length = 0;
    Mode mode;
    CombineOne combine;
    Table table;
    uint8_t samples[kLength];

    bool has(void* t, int px, int py) const { return t == texture && py == y && px >= x && px < x + length; }
    void use(void* t) {
        const Texture settings{t};
        texture = t, mode = settingsOf(settings), combine = kCombineOne[modeOf(settings)], table.get(settings);
        length = 0;
    }
    void fetch(void* t, int px, int py) {
        if (t != texture) use(t), tiles = nullptr;
        const Texture settings{t};
        x = px & -kLength, y = py, length = kLength;
        if (tiles) sampleRow(settings, Held{tiles}, x, y, kLength, samples);
        else textureSamples(t, x, y, kLength, samples);
    }
};
thread_local Stretch* t_ahead = nullptr;  // one for the brush and one for its second brush

}  // namespace

bool textureIsTiled(void* texture) { return Texture{texture}.tiled(); }

void textureSamples(void* texture, int x, int y, int count, uint8_t* samples) {
    const Texture t{texture};
    if (t.tiled()) sampleRow(t, Tiled{t.tiles()}, x, y, count, samples);
    else if (!copyRow(t, x, y, count, samples)) sampleRow(t, Flat{t.pixels(), t.stride()}, x, y, count, samples);
}

void textureApply(void* texture, const uint8_t* samples, int count, const uint32_t* m, uint32_t* out) {
    const Texture t{texture};
    const int* table = t_table.get(t);
    kCombine[modeOf(t)](settingsOf(t), table, samples, m, out, count);
}

void textureRow(void* texture, int x, int y, int count, const uint32_t* m, uint32_t* out) {
    constexpr int kChunk = 256;
    uint8_t samples[kChunk];
    for (int i = 0; i < count; i += kChunk) {
        const int n = std::min(kChunk, count - i);
        textureSamples(texture, x + i, y, n, samples);
        textureApply(texture, samples, n, m + i, out + i);
    }
}

static_assert(sizeof(Stretch) * 2 <= sizeof(TextureAhead));
TextureAhead::TextureAhead(Part first, Part second) {
    auto* const stretches = new (room_) Stretch[2];
    for (const auto& [part, stretch] : {std::pair{first, stretches}, std::pair{second, stretches + 1}}) {
        if (!part.texture || !part.tiles || !part.tiles->usable()) continue;
        const Texture t{part.texture};
        if (part.tiles->covers(t.width(), t.height())) stretch->tiles = part.tiles, stretch->use(part.texture);
    }
    t_ahead = stretches;
}
TextureAhead::~TextureAhead() { t_ahead = nullptr; }

int texturePixel(void* texture, int m, int x, int y) {
    if (Stretch* s = t_ahead) {
        if (s->texture != texture && (s->texture || s[1].texture == texture)) ++s;
        if (!s->has(texture, x, y)) s->fetch(texture, x, y);
        return s->combine(s->mode, s->table.value[s->samples[x - s->x]], m);
    }
    const uint32_t in = uint32_t(m);
    uint32_t out;
    textureRow(texture, x, y, 1, &in, &out);
    return int(out);
}

}  // namespace turbo
