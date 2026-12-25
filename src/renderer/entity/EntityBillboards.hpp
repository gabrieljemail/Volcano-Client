#pragma once
#ifndef VOLCANO_ENTITY_BILLBOARDS_H
#define VOLCANO_ENTITY_BILLBOARDS_H

namespace Volcano {

struct Application;
class BillboardScene;
class TextureManager;
namespace Engine { struct SceneView; }

// The parts of entities drawn as camera-facing quads: experience orbs, and the flames over anything on fire.
class EntityBillboards {
public:
    // Adds this frame's quads to `out`, farthest first since the pass writes no depth. Render thread; both backends'
    // BillboardPass call it. Does nothing on the menus or before `textures` is attached.
    static void Collect(Application* state, const Engine::SceneView& scene, const TextureManager* textures,
        BillboardScene& out);
};

} // namespace Volcano

#endif
