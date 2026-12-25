#version 450

// One quad of a screen overlay (see ScreenEffectScene): six vertices, no vertex buffer.
layout(push_constant) uniform Push {
    vec4 corners[4]; // Clip space x, y and w.
    vec4 uvs[2];     // Two corners' coordinates in each.
    vec4 color;
} push;

layout(location = 0) out vec2 outUv;
layout(location = 1) flat out vec4 outColor;

const int CORNERS[6] = int[](0, 1, 2, 0, 2, 3);

void main()
{
    int corner = CORNERS[gl_VertexIndex];
    vec4 position = push.corners[corner];
    gl_Position = vec4(position.xy, position.z * 0.5, position.z); // Always mid-depth: nothing tests it.

    vec4 pair = push.uvs[corner / 2];
    outUv = corner % 2 == 0 ? pair.xy : pair.zw;
    outColor = push.color;
}
