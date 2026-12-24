#pragma once
namespace turbo {
// Replaces CSP's wait for one of its two worker threads. CSP sleeps in steps of 4 ms and the worker never wakes it, so
// every phase of every dab took at least that long. This one returns as soon as the work is done, and helps meanwhile.
void waitForWorker(void* worker);
}  // namespace turbo
