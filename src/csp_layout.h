#pragma once
// Memory layout of the CLIP STUDIO PAINT (arm64) brush compositor, recovered by disassembly. Addresses and the few
// differences between versions come from targets/<version>.txt.
#include <cstdint>

#include "csp_build.h"

namespace turbo::csp {

// Since 5.1 the compositor and the brush plotter hold one more number each; what comes after it lies 4 bytes further.
// 4.1 plotters lack three pointers. Positions in the code are those of 5.0.4.
constexpr int inCompositor(int offset) { return layout::compositorInsert && offset >= layout::compositorInsert ? offset + 4 : offset; }
constexpr int inPlotter(int offset) {
    if (offset >= 0x178) offset -= layout::plotterCut;
    return layout::plotterInsert && offset >= layout::plotterInsert && offset < 0x238 ? offset + 4 : offset;
}

template <class T>
inline T& at(void* base, long offset) {
    return *reinterpret_cast<T*>(static_cast<char*>(base) + offset);
}

// One tile of an offscreen surface while it is being iterated.
struct Block {
    void* raw;
    uint8_t* plane0() const { return at<uint8_t*>(raw, 0x58); }   // alpha, or the 16-bit stroke mask
    uint8_t* plane1() const { return at<uint8_t*>(raw, 0x60); }   // BGRx colour
    int bytesPerSample1() const { return at<int>(raw, 0x84); }
    int pitch1() const { return at<int>(raw, 0x98); }
    int pitch0() const { return at<int>(raw, 0xa0); }
    explicit operator bool() const { return raw != nullptr; }
};

struct Rect {
    int left, top, right, bottom;
    Rect within(const Rect& o) const { return {left > o.left ? left : o.left, top > o.top ? top : o.top, right < o.right ? right : o.right, bottom < o.bottom ? bottom : o.bottom}; }
    bool contains(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
};

// Where CSP's image is mapped; lets replacements call helpers that are not redirected.
inline char* g_image = nullptr;

template <class F>
inline F function(uint64_t address) {
    return reinterpret_cast<F>(g_image + (address - 0x100000000));
}

// Moves a tiled surface iterator to pixel (x, y); afterwards the tile around it can be read directly.
struct Tile {
    const uint8_t* pixels;  // sample at (rect.left, rect.top) of plane 0, null when the tile is empty
    Rect rect;
    int step, pitch;  // bytes per pixel and per row
};

// CSP refuses pixels outside the part of the surface that was locked for the current job.
inline Rect locked(void* iterator) { return at<Rect>(iterator, 0x28); }

inline Tile seek(void* iterator, int x, int y) {
    function<void (*)(void*, int, int)>(address::iteratorSeek)(iterator, x, y);
    return {at<const uint8_t*>(iterator, 0x50), at<Rect>(iterator, 0x70), at<int>(iterator, 0x9c), at<int>(iterator, 0xa0)};
}

// Arguments of one compositing kernel call: `this` plus two packed corner points.
struct Composite {
    void* self;
    Block dst() const { return {at<void*>(self, 0x60)}; }
    Block backup() const { return {at<void*>(self, 0x78)}; }
    Block mask() const { return {at<void*>(self, 0x160)}; }
    Block colours() const { return {at<void*>(self, 0x168)}; }     // per-pixel brush colour
    Block selection() const { return {at<void*>(self, 0x150)}; }
    void* texture() const { return at<int>(self, 0x1ac) ? at<void*>(self, 0x8) : nullptr; }
    void* edge() const {
        void* e = at<void*>(self, 0x38);
        return e && at<int>(e, 0x18) ? e : nullptr;
    }
    // Since 5.1 there is a second kind of edge, which stays with CSP.
    bool otherEdge() const {
        void* e = at<void*>(self, 0x38);
        return layout::edgeKind && e && at<int>(e, layout::edgeKind) == 1;
    }
    bool mixesSecondBrush() const { return at<int>(self, 0x184) || at<int>(self, 0x194) || at<void*>(self, 0x170); }
    uint32_t writesAlpha() const { return at<uint32_t>(self, 0x1a0); }
    uint32_t opacity() const { return at<uint32_t>(self, 0x1a4); }   // 0..0x8000
    uint32_t red() const { return at<uint32_t>(self, inCompositor(0x1c8)); }
    uint32_t green() const { return at<uint32_t>(self, inCompositor(0x1cc)); }
    uint32_t blue() const { return at<uint32_t>(self, inCompositor(0x1d0)); }
};

using KernelFn = void (*)(void* self, uint64_t leftTop, uint64_t rightBottom);

inline Rect unpack(uint64_t lt, uint64_t rb) {
    return {int(uint32_t(lt)), int(lt >> 32), int(uint32_t(rb)), int(rb >> 32)};
}

}  // namespace turbo::csp
