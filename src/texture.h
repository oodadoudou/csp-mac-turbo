#pragma once
#include <cstdint>

namespace turbo {
class TipTiles;

// Paper texture along one row: out[i] = coverage m[i] (0..0x8000) after CSP's texture step at (x + i, y).
void textureRow(void* texture, int x, int y, int count, const uint32_t* m, uint32_t* out);
// The same in two steps. Sampling a tiled texture moves CSP's iterator, so only one thread may do it at a time.
bool textureIsTiled(void* texture);
void textureSamples(void* texture, int x, int y, int count, uint8_t* samples);
void textureApply(void* texture, const uint8_t* samples, int count, const uint32_t* m, uint32_t* out);
int texturePixel(void* texture, int m, int x, int y);  // CSP's own per-pixel entry point

// CSP asks for one pixel after the other. While one of these exists, this thread fetches them a stretch at a time; the
// settings and the picture of the textures must not change meanwhile.
class TextureAhead {
public:
    struct Part {
        void* texture = nullptr;
        const TipTiles* tiles = nullptr;  // when it is kept in tiles; shared by all threads
    };
    TextureAhead(Part first, Part second);
    ~TextureAhead();
    TextureAhead(const TextureAhead&) = delete;
    TextureAhead& operator=(const TextureAhead&) = delete;

private:
    alignas(16) char room_[2624];
};
}  // namespace turbo
