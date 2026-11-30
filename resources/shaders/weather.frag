#version 450

layout(set = 0, binding = 0) uniform sampler2DArray weatherTexture; // Layer 0 rain, 1 snow.

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec2 inLightAlpha;
layout(location = 2) flat in float inLayer;

layout(location = 0) out vec4 outColor;

void main()
{
    vec4 color = texture(weatherTexture, vec3(inUv, inLayer));
    float alpha = color.a * inLightAlpha.y;
    if (alpha < 0.01) discard;
    outColor = vec4(color.rgb * inLightAlpha.x, alpha);
}
