#version 450

// A map picture on a wall: one quad per item frame, six vertices, no vertex buffer.
layout(push_constant) uniform Push {
    mat4 viewProj;   // Projection * the view's rotation: positions are camera-relative.
    vec4 center;     // Camera-relative centre of the picture.
    vec4 right;      // Unit vectors along the picture's width and height.
    vec4 up;
    vec4 fog;        // Its color, then how much of it covers the picture.
} push;

layout(location = 0) out vec2 outUv;
layout(location = 1) flat out vec4 outFog;

const vec2 CORNERS[6] = vec2[](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main()
{
    vec2 corner = CORNERS[gl_VertexIndex];
    vec3 world = push.center.xyz + (push.right.xyz * corner.x + push.up.xyz * corner.y) * 0.5;
    gl_Position = push.viewProj * vec4(world, 1.0);
    outUv = vec2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5); // Up is the top row of the picture.
    outFog = push.fog;
}
