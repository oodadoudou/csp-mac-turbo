#pragma once
#include <atomic>

namespace turbo {
#if TURBO_DEV
extern std::atomic<bool> g_dabCheck;
extern std::atomic<int> g_dabsChecked, g_dabsDiffering;
#endif

// Stamps a brush tip into the stroke. CSP works out one row of a tile after the other and paints it at once, on the
// calling thread. Here the rows are listed first, then the tiles are shared between threads that each work with their
// own copy of CSP's state. Plain round tips stay with tips.cpp; they are fast enough on one thread.
struct DabOriginals {
    void (*span)(void* plotter, int left, int right, int y, int strength);  // one row of a round tip
    void (*tipSpan)(void* plotter, int left, int right, int y);             // one row of an image tip
    void (*softRound)(void* plotter, long leftTop, long rightBottom, double fade);
    void (*hardRound)(void* plotter, long leftTop, long rightBottom);
    void (*flatRound)(void* plotter, long leftTop, long rightBottom, int swap, double flatness, double angle);
    void (*tip)(void* plotter, const void* corners, int clipped);
    void (*uprightTip)(void* plotter, int width, int height, double scaleX, double scaleY);
};
extern DabOriginals g_cspDab;  // set before the first call

void dabSpan(void* plotter, int left, int right, int y, int strength);
void dabTipSpan(void* plotter, int left, int right, int y);
void dabSoftRound(void* plotter, long leftTop, long rightBottom, double fade);
void dabHardRound(void* plotter, long leftTop, long rightBottom);
void dabFlatRound(void* plotter, long leftTop, long rightBottom, int swap, double flatness, double angle);
void dabTip(void* plotter, const void* corners, int clipped);
void dabUprightTip(void* plotter, int width, int height, double scaleX, double scaleY);
}  // namespace turbo
