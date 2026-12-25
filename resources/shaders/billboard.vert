#version 450

// One instance per billboard: a quad turned by its constraint, drawn as six vertices.
layout(location = 0) in vec4 inPositionSize; // Camera-relative centre, then width.
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec4 inUv;           // u0, v0, u1, v1
layout(location = 3) in vec4 inParams;       // Layer, roll, constraint, height over width (0: square).
layout(location = 4) in vec4 inFog;          // Fog color, amount.

layout(push_constant) uniform Push {
    mat4 viewProj;                           // Projection * the view's rotation: positions are camera-relative.
    vec4 right;
    vec4 up;
} push;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;
layout(location = 2) flat out float outLayer;
layout(location = 3) flat out vec4 outFog;

const vec2 CORNERS[6] = vec2[](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

const int CONSTRAINT_VERTICAL = 1;
const int CONSTRAINT_HORIZONTAL = 2;

void main()
{
    vec2 corner = CORNERS[gl_VertexIndex];
    vec2 shaped = vec2(corner.x, corner.y * (inParams.w > 0.0 ? inParams.w : 1.0));
    float s = sin(inParams.y);
    float c = cos(inParams.y);
    vec2 rolled = vec2(c * shaped.x - s * shaped.y, s * shaped.x + c * shaped.y);

    vec3 right = push.right.xyz;
    vec3 up = push.up.xyz;
    vec3 flatRight = vec3(right.x, 0.0, right.z);
    int constraint = int(inParams.z + 0.5);
    if (constraint == CONSTRAINT_VERTICAL)
    {
        // Stands on the ground and turns to face the camera around the vertical axis.
        right = length(flatRight) > 1e-4 ? normalize(flatRight) : vec3(1.0, 0.0, 0.0);
        up = vec3(0.0, 1.0, 0.0);
    }
    else if (constraint == CONSTRAINT_HORIZONTAL)
    {
        // Lies flat on the ground, its top toward the camera's heading.
        right = length(flatRight) > 1e-4 ? normalize(flatRight) : vec3(1.0, 0.0, 0.0);
        up = cross(vec3(0.0, 1.0, 0.0), right);
    }

    vec3 world = inPositionSize.xyz + (right * rolled.x + up * rolled.y) * (inPositionSize.w * 0.5);
    gl_Position = push.viewProj * vec4(world, 1.0);

    vec2 t = corner * 0.5 + 0.5;
    outUv = vec2(mix(inUv.x, inUv.z, t.x), mix(inUv.w, inUv.y, t.y)); // Up is the top row of the texture.
    outColor = inColor;
    outLayer = inParams.x;
    outFog = inFog;
}
