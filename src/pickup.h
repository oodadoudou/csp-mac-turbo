#pragma once

namespace turbo {
// Smudge and blur brushes copy the picture under the dab first, then mix it with what the brush already carries.
struct PickupOriginals {
    int (*copy)(void* picture, int x, int y, int width, int height, void* surface, int fromX, int fromY);
};
extern PickupOriginals g_cspPickup;  // set before the first call

int pickupCopy(void* picture, int x, int y, int width, int height, void* surface, int fromX, int fromY);
void pickupMix(void* const* job, int row);  // one row
}  // namespace turbo
