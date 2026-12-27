#pragma once

namespace turbo {
// CSP's parallel loop: calls the function object `body` with 0..count-1, in any order and at the same time.
// macOS starts such work slowly and gives it a few threads only; smudging goes to the pool instead.
void parallelLoop(int count, void* body);

inline void (*g_cspParallelLoop)(int, void*) = nullptr;
}  // namespace turbo
