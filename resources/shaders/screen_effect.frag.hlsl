Texture2D<float4> overlay : register(t0);
SamplerState _overlay_sampler : register(s0);

static float4 outColor;
static float2 inUv;
static float4 inColor;

struct SPIRV_Cross_Input
{
    float2 inUv : TEXCOORD0;
    nointerpolation float4 inColor : TEXCOORD1;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

void frag_main()
{
    outColor = overlay.Sample(_overlay_sampler, inUv) * inColor;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    inUv = stage_input.inUv;
    inColor = stage_input.inColor;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
