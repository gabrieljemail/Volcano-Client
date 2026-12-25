#include "MapScene.hpp"

#include <mutex>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

namespace {

// Item frame facing indices: 0 down, 1 up, 2 north, 3 south, 4 west, 5 east.
const glm::vec3 FACING[6] = {
    { 0.0f, -1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f },
    { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f },
};

// How far in front of the frame's centre (which sits against the wall) the picture floats.
constexpr float FRONT_OFFSET = 0.06f;

} // namespace

void MapScene::CollectFrames(Application* state, const Engine::SceneView& scene, std::vector<MapQuad>& out)
{
    // Positions are camera-relative, so the view contributes only its rotation.
    glm::mat4 viewProj = scene.proj * glm::mat4(glm::mat3(scene.view));

    std::lock_guard<std::mutex> lock(state->entitiesMutex);
    for (const auto& [id, entity] : state->entities)
    {
        if (entity.mapId < 0 || entity.frameFacing < 0 || entity.frameFacing > 5) continue;
        if (glm::distance(entity.position, scene.cameraPosition) > MAX_DISTANCE) continue;

        glm::vec3 normal = FACING[entity.frameFacing];
        glm::vec3 up = entity.frameFacing < 2 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);

        MapQuad quad;
        quad.mapId = entity.mapId;
        quad.viewProj = viewProj;
        quad.center = entity.position - scene.cameraPosition + normal * FRONT_OFFSET;
        quad.right = glm::normalize(glm::cross(up, normal)); // Looking at the front, the picture's right hand side.
        quad.up = up;
        quad.fog = glm::vec4(scene.skyColor, scene.FogAt(quad.center));
        out.push_back(quad);
    }
}

} // namespace Volcano
