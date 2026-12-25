#version 450

// ImGui's vertices and projection (CrosshairRenderer draws with ImGui's layout).
layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec4 inColor;

layout(push_constant) uniform Push {
    vec2 scale;
    vec2 translate;
} push;

layout(location = 0) out vec4 fragColor;

void main() {
    fragColor = inColor;
    gl_Position = vec4(inPosition * push.scale + push.translate, 0.0, 1.0);
}
