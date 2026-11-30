cbuffer Push
{
    row_major float4x4 push_viewProj : packoffset(c0);
};


static float4 gl_Position;
static float3 inPosition;
static float2 outUv;
static float2 inUv;
static float2 outLightAlpha;
static float2 inLightAlpha;
static float outLayer;
static float inLayer;

struct SPIRV_Cross_Input
{
    float3 inPosition : TEXCOORD0;
    float2 inUv : TEXCOORD1;
    float2 inLightAlpha : TEXCOORD2;
    float inLayer : TEXCOORD3;
};

struct SPIRV_Cross_Output
{
    float2 outUv : TEXCOORD0;
    float2 outLightAlpha : TEXCOORD1;
    nointerpolation float outLayer : TEXCOORD2;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    gl_Position = mul(float4(inPosition, 1.0f), push_viewProj);
    outUv = inUv;
    outLightAlpha = inLightAlpha;
    outLayer = inLayer;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    inPosition = stage_input.inPosition;
    inUv = stage_input.inUv;
    inLightAlpha = stage_input.inLightAlpha;
    inLayer = stage_input.inLayer;
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.outUv = outUv;
    stage_output.outLightAlpha = outLightAlpha;
    stage_output.outLayer = outLayer;
    return stage_output;
}
