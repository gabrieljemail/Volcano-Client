#pragma once
#ifndef VOLCANO_MAP_SCENE_H
#define VOLCANO_MAP_SCENE_H

#include <cstdint>
#include <vector>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

struct Application;

// One map picture to draw: a quad through `center` spanned by `right` and `up` (each the quad's full width and height),
// all in the space `viewProj` takes (camera-relative for item frames, view space for the held map).
struct MapQuad
{
    int32_t mapId = -1;
    glm::mat4 viewProj{1.0f};
    glm::vec3 center{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    glm::vec4 fog{0.0f}; // Its color, then how much of it covers the picture.
};

// The CPU half of map drawing, shared by the Vulkan and Direct3D 11 map passes: which pictures hang in item frames
// around the player, and where. Render thread only.
class MapScene {
public:
    static constexpr float MAX_DISTANCE = 96.0f;

    // Appends a quad for every item frame within MAX_DISTANCE that holds a map.
    static void CollectFrames(Application* state, const Engine::SceneView& scene, std::vector<MapQuad>& out);
};

} // namespace Volcano

#endif
