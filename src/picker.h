#pragma once

struct mach_header_64;
#ifdef __OBJC__
@class NSEvent;
#endif

namespace turbo {
void showPicker(bool visible, const mach_header_64* image);  // main thread; does nothing in an unknown CSP build
#ifdef __OBJC__
void notePress(NSEvent* event);  // a press anywhere in CSP; the picker remembers colours painted with
#endif
}
