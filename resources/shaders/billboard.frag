#version 450

layout(set = 0, binding = 0) uniform sampler2DArray atlas;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in float inLayer;
layout(location = 3) flat in vec4 inFog;

layout(location = 0) out vec4 outColor;

void main()
{
    vec4 color = texture(atlas, vec3(inUv, inLayer)) * inColor;
    if (color.a < 0.02) discard;
    outColor = vec4(mix(color.rgb, inFog.rgb, inFog.a), color.a);
}
