static const float2 _19[6] = { (-1.0f).xx, float2(1.0f, -1.0f), 1.0f.xx, (-1.0f).xx, 1.0f.xx, float2(-1.0f, 1.0f) };

cbuffer Push
{
    row_major float4x4 push_viewProj : packoffset(c0);
    float4 push_center : packoffset(c4);
    float4 push_right : packoffset(c5);
    float4 push_up : packoffset(c6);
    float4 push_fog : packoffset(c7);
};


static float4 gl_Position;
static int gl_VertexIndex;
static float2 outUv;
static float4 outFog;

struct SPIRV_Cross_Input
{
    uint gl_VertexIndex : SV_VertexID;
};

struct SPIRV_Cross_Output
{
    float2 outUv : TEXCOORD0;
    nointerpolation float4 outFog : TEXCOORD1;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    float2 corner = _19[gl_VertexIndex];
    float3 world = push_center.xyz + (((push_right.xyz * corner.x) + (push_up.xyz * corner.y)) * 0.5f);
    gl_Position = mul(float4(world, 1.0f), push_viewProj);
    outUv = float2((corner.x * 0.5f) + 0.5f, 0.5f - (corner.y * 0.5f));
    outFog = push_fog;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    gl_VertexIndex = int(stage_input.gl_VertexIndex);
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.outUv = outUv;
    stage_output.outFog = outFog;
    return stage_output;
}
