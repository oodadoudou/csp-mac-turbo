#pragma once
#include <cstdint>

struct mach_header_64;

namespace turbo {
// Redirects CSP functions without touching its files: patched copies of the affected code pages, signed as part of
// this bundle, are mapped over the originals in this process only.
enum Feature : uint32_t { kBrushes = 1, kLiquify = 2, kPreview = 4, kSpacing = 8, kPicker = 16 };

struct Replacement {
    const char* name;  // as in targets.txt
    const void* function;
    uint32_t feature = kBrushes;
    bool always = false;  // stays active when hooks are switched off
};

bool openOwnFile();  // call while loading: an update may replace the file before the pages are mapped from it
bool installHooks(const mach_header_64* image, const Replacement* list, int count);
void enableHooks(bool on);       // switches between ours and CSP's code while running
void chooseFeatures(uint32_t features);  // which replacements "on" stands for
void* original(const char* name);  // callable copy of CSP's function
void* used(const mach_header_64* image, const char* name);  // a "use" line of targets.txt; null in any other CSP build
}  // namespace turbo
