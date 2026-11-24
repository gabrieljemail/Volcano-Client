#pragma once
#ifndef VOLCANO_GUI_PLAYER_PREVIEW_H
#define VOLCANO_GUI_PLAYER_PREVIEW_H

#include <cstdint>
#include <vector>

namespace Volcano::GUI {

// The player drawn in the inventory, following the mouse like vanilla's
// InventoryScreen.extractEntityInInventoryFollowsMouse. It is rasterized on the CPU from the player model JSONs and
// the skin's pixels, so the same code serves both render backends and the result can go straight into a Pincel image.
class PlayerPreview {
public:
    struct Look {
        // The mouse relative to the middle of the box, in vanilla GUI units (screen pixels / GUI scale).
        float mouseDx = 0.0f;
        float mouseDy = 0.0f;
    };

    // Draws into `rgba` (width x height, straight alpha, transparent where nothing is drawn).
    // `skin` is a 64x64 RGBA skin; `slim` picks the slim-armed model. `pixelsPerUnit` is the GUI scale: the box is
    // 49x70 GUI units in vanilla and the player is drawn 30 pixels per block, with the feet at the box's 63.9 mark.
    // False when the model files can't be read.
    static bool Render(const uint8_t* skin, bool slim, int width, int height, float pixelsPerUnit, const Look& look,
        std::vector<uint8_t>& rgba);

    static void ClearCache();
};

} // namespace Volcano::GUI

#endif
