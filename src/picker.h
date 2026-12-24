#pragma once

struct mach_header_64;

namespace turbo {
void showPicker(bool visible, const mach_header_64* image);  // main thread; does nothing in an unknown CSP build
}
