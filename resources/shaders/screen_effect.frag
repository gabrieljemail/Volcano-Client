#version 450

layout(set = 0, binding = 0) uniform sampler2D overlay;

layout(location = 0) in vec2 inUv;
layout(location = 1) flat in vec4 inColor;

layout(location = 0) out vec4 outColor;

void main()
{
    outColor = texture(overlay, inUv) * inColor;
}
