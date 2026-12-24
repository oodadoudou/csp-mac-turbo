#pragma once
#include "hooks.h"
#if TURBO_DEV
#include <vector>
struct mach_header_64;
namespace turbo::dev {
// Adds job timers, which stay active in both modes, and the side-by-side check around our kernels.
void wrap(std::vector<Replacement>& list);
void start(const mach_header_64* csp);  // listens for local.csp-mac-turbo.{on,off,check,record,bench} notifications
}  // namespace turbo::dev
#endif
