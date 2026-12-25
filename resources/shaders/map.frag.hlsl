Texture2D<float4> mapTexture : register(t0);
SamplerState _mapTexture_sampler : register(s0);

static float2 inUv;
static float4 outColor;
static float4 inFog;

struct SPIRV_Cross_Input
{
    float2 inUv : TEXCOORD0;
    nointerpolation float4 inFog : TEXCOORD1;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

void frag_main()
{
    float4 color = mapTexture.Sample(_mapTexture_sampler, inUv);
    outColor = float4(lerp(lerp(float3(0.7200000286102294921875f, 0.62000000476837158203125f, 0.4199999868869781494140625f), color.xyz, color.w.xxx), inFog.xyz, inFog.w.xxx), 1.0f);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    inUv = stage_input.inUv;
    inFog = stage_input.inFog;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
