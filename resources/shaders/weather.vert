#version 450

// One quad of falling rain or snow, six vertices per column (see WeatherScene).
layout(location = 0) in vec3 inPosition;   // Camera-relative.
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec2 inLightAlpha;
layout(location = 3) in float inLayer;

layout(push_constant) uniform Push {
    mat4 viewProj;                         // Projection * the view's rotation: positions are camera-relative.
} push;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec2 outLightAlpha;
layout(location = 2) flat out float outLayer;

void main()
{
    gl_Position = push.viewProj * vec4(inPosition, 1.0);
    outUv = inUv;
    outLightAlpha = inLightAlpha;
    outLayer = inLayer;
}
