#pragma once
#include <cstdint>

namespace turbo {
// Choices are kept in the defaults domain "local.csp-mac-turbo", which the control panel and switch.sh write as well.
// `apply` runs on the main thread at once and after every change.
void watchSettings(void (*apply)(bool enabled, uint32_t features));
void announceActive();  // tells the control panel which CSP process runs which build
}  // namespace turbo
