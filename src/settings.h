#pragma once
#include <cstdint>

#ifdef __OBJC__
@class NSUserDefaults;
#endif

namespace turbo {
// Choices are kept in the defaults domain "local.csp-mac-turbo", which the control panel and switch.sh write as well.
// `apply` runs on the main thread at once and after every change.
void watchSettings(void (*apply)(bool enabled, uint32_t features));
bool isOn(const char* key, bool otherwise);
void choose(const char* key, bool on);  // a choice the user made inside CSP
void announceActive();  // tells the control panel which CSP process runs which build
#ifdef __OBJC__
NSUserDefaults* settingsStore();
#endif
}  // namespace turbo
