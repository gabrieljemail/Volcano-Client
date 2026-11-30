Texture2DArray<float4> weatherTexture : register(t0);
SamplerState _weatherTexture_sampler : register(s0);

static float2 inUv;
static float inLayer;
static float2 inLightAlpha;
static float4 outColor;

struct SPIRV_Cross_Input
{
    float2 inUv : TEXCOORD0;
    float2 inLightAlpha : TEXCOORD1;
    nointerpolation float inLayer : TEXCOORD2;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

void frag_main()
{
    float4 color = weatherTexture.Sample(_weatherTexture_sampler, float3(inUv, inLayer));
    float alpha = color.w * inLightAlpha.y;
    if (alpha < 0.00999999977648258209228515625f)
    {
        discard;
    }
    outColor = float4(color.xyz * inLightAlpha.x, alpha);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    inUv = stage_input.inUv;
    inLayer = stage_input.inLayer;
    inLightAlpha = stage_input.inLightAlpha;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
