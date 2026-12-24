#pragma once
// Development builds only: the bytes of the tiles a job writes to, so that it can be done twice and compared.
#include <cstring>
#include <utility>
#include <vector>

#include "cursor.h"

namespace turbo {
class TileBytes {
public:
    // The iterator has to be locked for writing; (x, y) is any pixel of the tile.
    void add(void* iterator, int x, int y) {
        const csp::Tile tile = csp::seek(iterator, x, y);
        if (!tile.pixels) return;
        const size_t height = size_t(csp::Cursor::tileSize(iterator).bottom);
        auto* first = const_cast<uint8_t*>(tile.pixels);
        planes_.push_back({first, size_t(tile.pitch) * height});
        if (const int pitch = csp::at<int>(iterator, 0x98)) planes_.push_back({first + csp::at<int>(iterator, 0x90), size_t(pitch) * height});
    }
    std::vector<uint8_t> read() const {
        std::vector<uint8_t> all;
        for (const auto& [at, size] : planes_) all.insert(all.end(), at, at + size);
        return all;
    }
    void write(const std::vector<uint8_t>& all) const {
        size_t from = 0;
        for (const auto& [at, size] : planes_) memcpy(at, all.data() + from, size), from += size;
    }

private:
    std::vector<std::pair<uint8_t*, size_t>> planes_;
};
}  // namespace turbo
