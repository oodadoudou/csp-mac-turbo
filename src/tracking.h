#pragma once
namespace turbo {
// While a slider is dragged, CSP first waits 16 ms for a key or a released button before it takes each movement.
void quickTracking(bool on);
}
