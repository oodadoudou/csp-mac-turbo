#pragma once
// All tiles of a brush tip or a paper texture, looked up once for a dab or a job. CSP takes a lock for every tile it moves to, and several threads that
// read the same tip would spend their time waiting for each other.
#include <algorithm>
#include <list>
#include <vector>

#include "csp_layout.h"
#include "cursor.h"

namespace turbo {

struct TipTile {
    csp::Tile alpha;
    const uint8_t* colour;  // of the pixel at the corner of the tile
    int step, pitch;

    // The tile of (x, y), which must be inside the part that the iterator has locked.
    static TipTile find(void* iterator, int x, int y) {
        TipTile t{csp::seek(iterator, x, y), csp::at<const uint8_t*>(iterator, 0x60), csp::at<int>(iterator, 0x94), csp::at<int>(iterator, 0x98)};
        if (t.colour) t.colour -= long(x - t.alpha.rect.left) * t.step + long(y - t.alpha.rect.top) * t.pitch;
        return t;
    }
};

class TipTiles {
public:
    // Empty when the tip has more tiles than are worth holding.
    explicit TipTiles(void* iterator) : iterator_(iterator), whole_(csp::locked(iterator)), size_(csp::Cursor::tileSize(iterator)) {
        if (size_.right <= 0 || size_.bottom <= 0 || whole_.left < 0 || whole_.top < 0 || whole_.right <= whole_.left || whole_.bottom <= whole_.top) return;
        const int columns = (whole_.right - 1) / size_.right + 1, rows = (whole_.bottom - 1) / size_.bottom + 1;
        if (long(columns) * rows > kMost) return;
        columns_ = columns;
        tiles_.reserve(size_t(columns) * rows);
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                const int x = std::max(c * size_.right, whole_.left), y = std::max(r * size_.bottom, whole_.top);
                tiles_.push_back(whole_.contains(x, y) ? TipTile::find(holders_.emplace_back(iterator).get(), x, y) : TipTile{});
            }
    }
    bool usable() const { return !tiles_.empty(); }
    bool covers(int width, int height) const { return whole_.left == 0 && whole_.top == 0 && whole_.right >= width && whole_.bottom >= height; }
    bool of(void* surface) const { return csp::at<void*>(iterator_, 0x8) == surface; }
    const TipTile& at(int x, int y) const { return tiles_[size_t(y / size_.bottom * columns_ + x / size_.right)]; }

    // What the current thread reads from, while one of these exists.
    class Use {
    public:
        explicit Use(const TipTiles* tiles) { t_current = tiles; }
        ~Use() { t_current = nullptr; }
        Use(const Use&) = delete;
        Use& operator=(const Use&) = delete;
    };
    static const TipTiles* current() { return t_current; }

private:
    static constexpr long kMost = 256;
    static inline thread_local const TipTiles* t_current = nullptr;
    void* iterator_;
    csp::Rect whole_, size_;
    int columns_ = 0;
    std::list<csp::Cursor> holders_;  // each keeps its tile in memory
    std::vector<TipTile> tiles_;
};

}  // namespace turbo
