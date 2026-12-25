#pragma once
#ifndef CAMERA_UBO_H
#define CAMERA_UBO_H

#include <cstdint>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

struct CameraUBO {
    glm::mat4 view;
    glm::mat4 proj;
    // 1.0 = normal per-block lighting, 0.0 = full-bright ("G" toggle). Float
    // for std140, not bool.
    float lightingEnabled = 1.0f;

    // Vanilla's Brightness slider (0=Moody, 1=Bright) - see terrain.frag's NotGamma.
    float brightnessFactor = 0.5f;

    // Sky-light channel's day/night multiplier (0 at midnight, 1 at noon) -
    // block light stays constant, matching vanilla.
    float skyLightFactor = 1.0f;

    // LightCurve's falloff (Graphics.LightFalloff): 0 = linear, 3 = vanilla.
    float lightFalloff = 3.0f;

    // Vanilla's hardcoded per-face diffuse shading (LevelRenderer::getShade)
    // - a flat multiplier by which cardinal direction a face points, giving
    // terrain a "lit from above" look independent of the real light level.
    // Configurable via Graphics.Shading.* rather than hardcoded in the
    // shader so a shader pack (or a future "flat lighting" toggle) can
    // override it. Indexed in terrain.frag by the packed vertex's
    // normalIndex
    float shadeTop = 1.0f;
    float shadeBottom = 0.4f;
    float shadeNorthSouth = 0.8f;
    float shadeEastWest = 0.6f;

    // Distance fog toward the horizon sky color (rgb; w unused), measured
    // cylindrically from cameraPosition (xyz; w unused). std140 offsets 160,
    // 176, 192, 196
    glm::vec4 fogColor{0.0f};
    glm::vec4 cameraPosition{0.0f};
    float fogStart = 0.0f;
    float fogEnd = 0.0f;

    // Specular on terrain and water: overall strength (0 = off,
    // Graphics.Specular), seconds since start (water ripples), then the
    // direction toward the sun (xyz; the moon is opposite). std140 offsets
    // 200, 204, 208.
    float specularStrength = 0.5f;
    float time = 0.0f;
    glm::vec4 sunDirection{0.0f, 1.0f, 0.0f, 0.0f};

    // Shadow receiving (see ShadowPass): three cascades, nearest first. Written
    // per frame through VulkanRenderEngine::SetShadows. std140 offsets 224
    // (matrices), 416, 432, 448, 464.
    glm::mat4 shadowViewProj[3] = { glm::mat4(1.0f), glm::mat4(1.0f), glm::mat4(1.0f) };
    glm::vec4 shadowParams{0.0f};   // x darkness, y one texel in uv, w debug view
    glm::vec4 shadowSplits{0.0f};   // x,y,z: far view distance of each cascade
    glm::vec4 shadowTexels{0.0f};   // x,y,z: blocks per texel of each cascade
    glm::vec4 shadowRanges{1.0f};   // x,y,z: depth span of each cascade, in blocks

    // What the camera is in and the player's status effects: x,y where that fog starts and ends (over the straight
    // distance), z night vision 0-1, w the light Darkness takes away.
    // std140 offset 480.
    glm::vec4 vision{1.0e6f, 1.0e6f + 1.0f, 0.0f, 0.0f};

    // Dynamic lights (DynamicLightSet): x of the count, then the sources. Last, so shorter shader blocks still fit.
    // std140 offsets 496, 512.
    glm::ivec4 dynamicLightCount{0};
    glm::vec4 dynamicLights[DynamicLightSet::MAX]{};

    void SetDynamicLights(const DynamicLightSet& set)
    {
        dynamicLightCount.x = set.count;
        for (int i = 0; i < set.count; i++) dynamicLights[i] = set.lights[i];
    }

    static glm::vec4 Vision(const Engine::SceneView& scene)
    {
        return glm::vec4(scene.mediumFogStart, scene.mediumFogEnd, scene.nightVision, scene.darknessPulse);
    }
};

} // namespace Volcano

#endif
