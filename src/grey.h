#pragma once
#ifdef __OBJC__
@class NSEvent;
#endif

namespace turbo {
// Shows CSP's canvases in greys as light as their colours, to judge values. The picture itself, the colour wheel and
// everything else stay as they are. Main thread only.
void showGrey(bool on);
bool hasGrey();
#ifdef __OBJC__
bool isOnCanvas(NSEvent* press);
#endif
}  // namespace turbo
