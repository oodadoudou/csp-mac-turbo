#pragma once
#include <algorithm>
#include <type_traits>

namespace turbo {
// CSP paints with two worker threads whatever the machine. These helpers lend them the other performance cores.
// Runs task(context, 0..count-1); returns when all are done. Several threads may call it at the same time.
void forkJoin(int count, void (*task)(void* context, int index), void* context);

// For a thread that has to wait anyway: works on whatever forkJoin has open. False when there was nothing to do.
bool helpOnce();
inline void relax() {
    for (int i = 0; i < 16; ++i) __asm__ volatile("yield");
}

// Calls body(firstRow, endRow) for bands of rows. Bands run at the same time, so they must not share mutable state.
template <class Body>
void forEachBand(int rows, int width, int pixelsPerBand, Body&& body) {
    constexpr int kMaxBands = 16;
    const int bands = std::clamp(int(long(rows) * width / pixelsPerBand), 1, std::min(kMaxBands, std::max(rows, 1)));
    if (bands == 1) return body(0, rows);
    struct Context {
        std::remove_reference_t<Body>* body;
        int rows, bands;
    } context{&body, rows, bands};
    forkJoin(bands, [](void* raw, int i) {
        const Context& c = *static_cast<Context*>(raw);
        (*c.body)(c.rows * i / c.bands, c.rows * (i + 1) / c.bands);
    }, &context);
}
}  // namespace turbo
