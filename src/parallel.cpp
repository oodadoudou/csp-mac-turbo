#include "parallel.h"

#include <pthread.h>

#include <algorithm>
#include <cstdint>

#include "csp_layout.h"
#include "pool.h"

namespace turbo {
namespace {

constexpr int kMostParts = 64;  // rows are too little work to be handed out one at a time

// A boost::function: a table whose second entry calls it, with a mark in the lowest bit, and then the function's own data.
struct Body {
    using Call = void (*)(void* data, int index);
    void* data;
    Call call;
    explicit Body(void* raw) : data(static_cast<char*>(raw) + 8), call(nullptr) {
        const uintptr_t table = csp::at<uintptr_t>(raw, 0) & ~uintptr_t(1);
        if (table) call = csp::at<Call>(reinterpret_cast<void*>(table), 8);
    }
};

struct Loop {
    Body body;
    int count, parts;
};

// Loops over the screen take locks for every tile: more threads would wait for each other, and their cores would be missing
// elsewhere. Carrying colour along takes none.
bool lockFree(const Body& body) { return address::pickupMix && body.call == csp::function<Body::Call>(address::pickupMix); }

}  // namespace

void parallelLoop(int count, void* raw) {
    Loop loop{Body(raw), count, std::min(count, kMostParts)};
    if (count < 2 || !lockFree(loop.body) || !pthread_main_np()) return g_cspParallelLoop(count, raw);
    forkJoin(loop.parts, [](void* context, int part) {
        const Loop& l = *static_cast<Loop*>(context);
        const auto from = [&](int p) { return int(long(l.count) * p / l.parts); };
        for (int i = from(part), end = from(part + 1); i < end; ++i) l.body.call(l.body.data, i);
    }, &loop);
}

}  // namespace turbo
