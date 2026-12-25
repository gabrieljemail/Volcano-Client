#version 450

layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    float lightingEnabled;
    float brightnessFactor;
    float skyLightFactor;
    float lightFalloff;
    float shadeTop;
    float shadeBottom;
    float shadeNorthSouth;
    float shadeEastWest;
    vec4 fogColor;
    vec4 cameraPosition;
    float fogStart;
    float fogEnd;
    float specularStrength;
    float time;
    vec4 sunDirection;
    mat4 shadowViewProj[3];
    vec4 shadowParams; // x darkness, y texel (uv), w debug view
    vec4 shadowSplits; // far view distance of each cascade
    vec4 shadowTexels; // blocks per texel of each cascade
    vec4 shadowRanges; // depth span of each cascade, in blocks
    vec4 vision; // x,y start and end of the fog the camera is in, z night vision, w darkness
    ivec4 dynamicLightCount; // x: how many dynamicLights are set
    vec4 dynamicLights[16]; // xyz: camera-relative position, w: level
} camera;

layout(set = 1, binding = 0) uniform sampler2DArray textureArray;

layout(location = 0) in vec2 fragUV;
layout(location = 1) flat in uint fragLayer;
layout(location = 2) in float fragSkyLight;
layout(location = 3) flat in uint fragBiomeTinted;
layout(location = 4) in float fragBlockLight;
layout(location = 5) in float fragAOMultiplier;
layout(location = 6) in float fragFaceShade;
layout(location = 7) in vec3 fragViewOffset;
layout(location = 8) in float fragChunkFade;
layout(location = 9) flat in vec4 fragSpecular;
layout(location = 10) in vec3 fragTint;
#ifdef SHADOWS
layout(set = 2, binding = 0) uniform sampler2DArrayShadow shadowMap;

// 1 = lit, 0 = shadowed. Picks the tightest cascade covering this pixel's view
// depth, pushes the lookup off the surface along `normal`, and averages a
// 3x3 PCF. `facing` (how squarely the surface meets the sun, 0 = edge-on)
// scales the bias. Beyond the last cascade, or off a cascade's map, is lit.
float ShadowFactor(vec3 viewOffset, vec3 normal, float facing) {
    // Depth along the camera's view direction: what the cascades were sliced by.
    float distance = -dot(vec3(camera.view[0][2], camera.view[1][2], camera.view[2][2]), viewOffset);
    int cascade = int(step(camera.shadowSplits.x, distance) + step(camera.shadowSplits.y, distance));

    float texelWorld = camera.shadowTexels[cascade];
    vec3 world = viewOffset + camera.cameraPosition.xyz + normal * (texelWorld * 1.2);
    vec4 clip = camera.shadowViewProj[cascade] * vec4(world, 1.0);
    vec2 uv = clip.xy * 0.5 + 0.5;

    // Blocks of depth bias: a fraction of a texel, more as the surface turns edge-on.
    float biasBlocks = texelWorld * 0.7 * (1.0 + 2.0 * (1.0 - facing)) + 0.03;
    float depth = clip.z - biasBlocks / camera.shadowRanges[cascade];

    float texel = camera.shadowParams.y;
    float lit = 0.0;
    // Four taps a quarter texel out; each is already a bilinear 2x2 compare, so the
    // blur is about half the width (and under half the cost) of a 3x3 grid.
    vec2 spread = vec2(0.25) * texel;
    lit += texture(shadowMap, vec4(uv + vec2(-spread.x, -spread.y), float(cascade), depth));
    lit += texture(shadowMap, vec4(uv + vec2( spread.x, -spread.y), float(cascade), depth));
    lit += texture(shadowMap, vec4(uv + vec2(-spread.x,  spread.y), float(cascade), depth));
    lit += texture(shadowMap, vec4(uv + vec2( spread.x,  spread.y), float(cascade), depth));
    lit *= 0.25;

    float inside = step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0)
        * step(clip.z, 1.0) * (1.0 - step(camera.shadowSplits.z, distance));
    return mix(1.0, lit, inside);
}
#endif

layout(location = 0) out vec4 outColor;

// Light level -> brightness, bowed toward dark so dim light is common and
// only levels near 15 read as bright. falloff 3 is vanilla's
// level / (4 - 3 * level) (Lightmap.getBrightness); 0 is linear.
float LightCurve(float level, float falloff) {
    return level / (1.0 + falloff * (1.0 - level));
}

// Remaps LightCurve's [0,1] output to the final brightness multiplier.
const float BRIGHTNESS_FLOOR = 0.05;
const float BRIGHTNESS_CEILING = 1.0;

// Sky-only light caps below BRIGHTNESS_CEILING so a real light source still
// reads as glowing next to it.
const float AMBIENT_CEILING = 0.85;

// Vanilla's own "Bright" curve (see the real notGamma(vec3) in
// resources/minecraft/assets/minecraft/shaders/core/lightmap.fsh)
float NotGamma(float level) {
    float inverted = 1.0 - level;
    return 1.0 - (inverted * inverted * inverted * inverted);
}

// The stronger of two fogs: the render distance's over a cylinder (looking up/down doesn't change it), and that of
// what the camera is in over the straight distance.
float FogFactor(vec3 offset) {
    float cylinder = max(length(offset.xz), abs(offset.y));
    float distance = (cylinder - camera.fogStart) / max(camera.fogEnd - camera.fogStart, 0.001);
    float medium = (length(offset) - camera.vision.x) / max(camera.vision.y - camera.vision.x, 0.001);
    return clamp(max(distance, medium), 0.0, 1.0);
}

// Night vision lifts the light and Darkness takes some away, before the brightness setting. See SceneView::EffectLight.
float EffectLight(float light) {
    return clamp(light + max(camera.vision.z * 0.6 - 0.05, 0.0) - camera.vision.w, 0.0, 1.0);
}

// Block light (0 to 1) from the dynamic lights, one level less per block. See DynamicLight.hpp.
float DynamicLight(vec3 offset) {
    float level = 0.0;
    for (int i = 0; i < camera.dynamicLightCount.x; i++) {
        level = max(level, camera.dynamicLights[i].w - distance(offset, camera.dynamicLights[i].xyz));
    }
    return level / 15.0;
}

// Blinn-Phong glint from the sun by day and a dimmer one from the moon at
// night, only on shiny blocks and only where the sky reaches. Returns the
// amount to add to the lit color.
vec3 Specular(vec3 viewOffset) {
    float shininess = fragSpecular.w;
    if (shininess <= 0.0 || camera.specularStrength <= 0.0 || camera.lightingEnabled < 0.5) return vec3(0.0);

    vec3 sun = camera.sunDirection.xyz;
    float day = smoothstep(-0.05, 0.15, sun.y);
    vec3 lightDir = normalize(mix(-sun, sun, day));
    float intensity = mix(0.2, 1.0, day);

    vec3 normal = fragSpecular.xyz;
    vec3 viewDir = normalize(-viewOffset);
    vec3 halfway = normalize(lightDir + viewDir);
    float facing = max(dot(normal, lightDir), 0.0);
    float highlight = pow(max(dot(normal, halfway), 0.0), mix(8.0, 128.0, shininess));

    float sky = fragSkyLight * fragSkyLight;
    return vec3(1.0) * highlight * facing * sky * intensity * mix(0.15, 1.0, shininess) * camera.specularStrength;
}

void main() {
    vec4 texColor = texture(textureArray, vec3(fragUV, float(fragLayer)));

    // BiomeColors.hpp's BiomeTint: 0 is untinted; every other mode multiplies by the color the mesher baked into
    // the vertex (blended over the neighbouring biomes). Mode 7 is the grass block's side, whose alpha channel is
    // a mask of the pixels that are grass overlay (tinted) as against dirt (not): the layer is opaque, so the
    // mask is read from alpha and the face is then fully opaque.
    vec3 tint = vec3(1.0);
    if (fragBiomeTinted == 7u) {
        float mask = clamp((texColor.a - 0.5) * 2.0, 0.0, 1.0);
        tint = mix(vec3(1.0), fragTint, mask);
        texColor.a = 1.0;
    } else if (fragBiomeTinted != 0u) {
        tint = fragTint;
    }

    // Leaves (and any other cube with see-through texels) are drawn here as opaque cubes, so their empty texels must be
    // cut out rather than drawn as the black they are stored as.
    if (texColor.a < 0.5) discard;

    // skyLightFactor scales the sky channel only — block light stays
    // constant day or night, matching a torch/glowstone.
    float skyLevel = fragSkyLight;
#ifdef SHADOWS
    // Shadow only dims the sky channel, so torches still light shaded ground.
    float sunFacing = dot(fragSpecular.xyz, camera.sunDirection.xyz);
    // A face turned away from the sun is in shadow by definition.
    float shadow = ShadowFactor(fragViewOffset, fragSpecular.xyz, max(sunFacing, 0.0)) * step(0.001, sunFacing);
    skyLevel *= mix(1.0 - camera.shadowParams.x, 1.0, shadow);
#endif
    float skyBrightness = mix(BRIGHTNESS_FLOOR, BRIGHTNESS_CEILING, LightCurve(skyLevel, camera.lightFalloff) * camera.skyLightFactor);
    float blockBrightness = mix(BRIGHTNESS_FLOOR, BRIGHTNESS_CEILING, LightCurve(max(fragBlockLight, DynamicLight(fragViewOffset)), camera.lightFalloff));
    float ambient = min(skyBrightness, AMBIENT_CEILING);
    float light = EffectLight(max(ambient, blockBrightness));

    // Apply AO to lighting.
    light *= fragAOMultiplier;

    // Final = (1-γ)*moody + γ*bright — vanilla's gamma blend. Fullbright
    // skips this entirely rather than blending toward γ=0.
    light = camera.lightingEnabled > 0.5 ? mix(light, NotGamma(light), camera.brightnessFactor) : 1.0;

    // fragFaceShade is fully resolved by terrain.vert (see its own comment
    // for why the branch lives there and not here) — a plain multiply, no
    // branching in this stage at all.
    vec3 color = texColor.rgb * tint * light * fragFaceShade + Specular(fragViewOffset);
#ifdef SHADOWS
    if (camera.shadowParams.w > 0.5) {
        // Debug view: blue outside the map, magenta where shadowed.
        bool outside = -dot(vec3(camera.view[0][2], camera.view[1][2], camera.view[2][2]), fragViewOffset) > camera.shadowSplits.z;
        color = outside ? mix(color, vec3(0.0, 0.2, 1.0), 0.6)
                        : mix(vec3(1.0, 0.0, 1.0), color, shadow);
    }
#endif
    vec3 foggedColor = mix(color, camera.fogColor.rgb, FogFactor(fragViewOffset));
    outColor = vec4(mix(camera.fogColor.rgb, foggedColor, fragChunkFade), texColor.a);
}
