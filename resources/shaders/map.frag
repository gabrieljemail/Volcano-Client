#version 450

layout(set = 0, binding = 0) uniform sampler2D mapTexture;

layout(location = 0) in vec2 inUv;
layout(location = 1) flat in vec4 inFog;
layout(location = 0) out vec4 outColor;

// Where the map has no colour yet, the paper shows through, as it does in vanilla.
const vec3 PAPER = vec3(0.72, 0.62, 0.42);

void main()
{
    vec4 color = texture(mapTexture, inUv);
    outColor = vec4(mix(mix(PAPER, color.rgb, color.a), inFog.rgb, inFog.a), 1.0);
}
