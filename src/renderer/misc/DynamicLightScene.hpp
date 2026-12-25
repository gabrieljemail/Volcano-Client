// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/dynamic_lights.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_DYNAMIC_LIGHT_SCENE_H
#define VOLCANO_DYNAMIC_LIGHT_SCENE_H

#include "DynamicLight.hpp"

namespace Volcano {

struct Application;
struct ItemStack;
namespace Engine { struct SceneView; }

// Gathers what glows near the camera (Graphics.DynamicLights, off by default): items held by the player and mobs,
// dropped items and entities on fire. Both backends read the result from SceneView::dynamicLights.
class DynamicLightScene {
public:
    // Fills scene.dynamicLights; needs cameraPosition and menuBackground set. Render thread; takes
    // entitiesMutex and inventory.mutex, one at a time.
    static void Collect(Application* state, Engine::SceneView& scene);

    // How brightly an item glows when held or dropped, 0 to 15: as its block's default state does.
    static int ItemLevel(const ItemStack& stack);
};

} // namespace Volcano

#endif
