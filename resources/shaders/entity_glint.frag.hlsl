cbuffer CameraUBO : register(b0)
{
    row_major float4x4 camera_view : packoffset(c0);
    row_major float4x4 camera_proj : packoffset(c4);
    float camera_lightingEnabled : packoffset(c8);
    float camera_brightnessFactor : packoffset(c8.y);
    float camera_skyLightFactor : packoffset(c8.z);
    float camera_lightFalloff : packoffset(c8.w);
    float camera_shadeTop : packoffset(c9);
    float camera_shadeBottom : packoffset(c9.y);
    float camera_shadeNorthSouth : packoffset(c9.z);
    float camera_shadeEastWest : packoffset(c9.w);
    float4 camera_fogColor : packoffset(c10);
    float4 camera_cameraPosition : packoffset(c11);
    float camera_fogStart : packoffset(c12);
    float camera_fogEnd : packoffset(c12.y);
    float camera_specularStrength : packoffset(c12.z);
    float camera_time : packoffset(c12.w);
    float4 camera_sunDirection : packoffset(c13);
    row_major float4x4 camera_shadowViewProj[3] : packoffset(c14);
    float4 camera_shadowParams : packoffset(c26);
    float4 camera_shadowSplits : packoffset(c27);
    float4 camera_shadowTexels : packoffset(c28);
    float4 camera_shadowRanges : packoffset(c29);
    float4 camera_vision : packoffset(c30);
};

Texture2D<float4> armorTexture : register(t0);
SamplerState _armorTexture_sampler : register(s0);
Texture2D<float4> glintTexture : register(t0);
SamplerState _glintTexture_sampler : register(s0);

static float2 fragUV;
static float4 outColor;
static float3 fragViewOffset;
static float3 fragNormal;
static float4 fragHurt;

struct SPIRV_Cross_Input
{
    float3 fragNormal : TEXCOORD0;
    float2 fragUV : TEXCOORD1;
    float4 fragHurt : TEXCOORD2;
    float3 fragViewOffset : TEXCOORD3;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

float FogFactor(float3 offset)
{
    float cylinder = max(length(offset.xz), abs(offset.y));
    float _distance = (cylinder - camera_fogStart) / max(camera_fogEnd - camera_fogStart, 0.001000000047497451305389404296875f);
    float medium = (length(offset) - camera_vision.x) / max(camera_vision.y - camera_vision.x, 0.001000000047497451305389404296875f);
    return clamp(max(_distance, medium), 0.0f, 1.0f);
}

void frag_main()
{
    if (armorTexture.Sample(_armorTexture_sampler, fragUV).w < 0.5f)
    {
        discard;
    }
    float2 scaled = fragUV * 0.1599999964237213134765625f;
    float2 tilted = float2((0.9848077297210693359375f * scaled.x) - (0.173648178577423095703125f * scaled.y), (0.173648178577423095703125f * scaled.x) + (0.9848077297210693359375f * scaled.y));
    float2 uv = tilted + float2(-frac(camera_time / 27.5f), frac(camera_time / 7.5f));
    float3 param = fragViewOffset;
    outColor = float4((glintTexture.Sample(_glintTexture_sampler, uv).xyz * 0.75f) * (1.0f - FogFactor(param)), 1.0f);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    fragUV = stage_input.fragUV;
    fragViewOffset = stage_input.fragViewOffset;
    fragNormal = stage_input.fragNormal;
    fragHurt = stage_input.fragHurt;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
