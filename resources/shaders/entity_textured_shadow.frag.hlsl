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
    int4 camera_dynamicLightCount : packoffset(c31);
    float4 camera_dynamicLights[16] : packoffset(c32);
};

Texture2DArray<float4> shadowMap : register(t0);
SamplerComparisonState _shadowMap_sampler : register(s0);
Texture2D<float4> skinTexture : register(t0);
SamplerState _skinTexture_sampler : register(s0);

static float2 fragUV;
static float3 fragNormal;
static float3 fragViewOffset;
static float2 fragLight;
static float3 fragTint;
static float4 fragHurt;
static float4 outColor;

struct SPIRV_Cross_Input
{
    float3 fragNormal : TEXCOORD0;
    float2 fragUV : TEXCOORD1;
    float4 fragHurt : TEXCOORD2;
    float3 fragViewOffset : TEXCOORD3;
    nointerpolation float2 fragLight : TEXCOORD4;
    nointerpolation float3 fragTint : TEXCOORD5;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

float ShadowFactor(float3 viewOffset, float3 normal, float facing)
{
    float _distance = -dot(float3(camera_view[0].z, camera_view[1].z, camera_view[2].z), viewOffset);
    int cascade = int(step(camera_shadowSplits.x, _distance) + step(camera_shadowSplits.y, _distance));
    float texelWorld = camera_shadowTexels[cascade];
    float3 world = (viewOffset + camera_cameraPosition.xyz) + (normal * (texelWorld * 1.2000000476837158203125f));
    float4 clip = mul(float4(world, 1.0f), camera_shadowViewProj[cascade]);
    float2 uv = (clip.xy * 0.5f) + 0.5f.xx;
    float biasBlocks = ((texelWorld * 0.699999988079071044921875f) * (1.0f + (2.0f * (1.0f - facing)))) + 0.02999999932944774627685546875f;
    float depth = clip.z - (biasBlocks / camera_shadowRanges[cascade]);
    float texel = camera_shadowParams.y;
    float lit = 0.0f;
    float2 spread = 0.25f.xx * texel;
    float4 _172 = float4(uv + float2(-spread.x, -spread.y), float(cascade), depth);
    lit += shadowMap.SampleCmp(_shadowMap_sampler, _172.xyz, _172.w);
    float4 _191 = float4(uv + float2(spread.x, -spread.y), float(cascade), depth);
    lit += shadowMap.SampleCmp(_shadowMap_sampler, _191.xyz, _191.w);
    float4 _210 = float4(uv + float2(-spread.x, spread.y), float(cascade), depth);
    lit += shadowMap.SampleCmp(_shadowMap_sampler, _210.xyz, _210.w);
    float4 _228 = float4(uv + float2(spread.x, spread.y), float(cascade), depth);
    lit += shadowMap.SampleCmp(_shadowMap_sampler, _228.xyz, _228.w);
    lit *= 0.25f;
    float inside = ((((step(0.0f, uv.x) * step(uv.x, 1.0f)) * step(0.0f, uv.y)) * step(uv.y, 1.0f)) * step(clip.z, 1.0f)) * (1.0f - step(camera_shadowSplits.z, _distance));
    return lerp(1.0f, lit, inside);
}

float LightCurve(float level, float falloff)
{
    return level / (1.0f + (falloff * (1.0f - level)));
}

float DynamicLight(float3 offset)
{
    float level = 0.0f;
    for (int i = 0; i < camera_dynamicLightCount.x; i++)
    {
        level = max(level, camera_dynamicLights[i].w - distance(offset, camera_dynamicLights[i].xyz));
    }
    return level / 15.0f;
}

float EffectLight(float light)
{
    return clamp((light + max((camera_vision.z * 0.60000002384185791015625f) - 0.0500000007450580596923828125f, 0.0f)) - camera_vision.w, 0.0f, 1.0f);
}

float NotGamma(float level)
{
    float inverted = 1.0f - level;
    return 1.0f - (((inverted * inverted) * inverted) * inverted);
}

float FogFactor(float3 offset)
{
    float cylinder = max(length(offset.xz), abs(offset.y));
    float _distance = (cylinder - camera_fogStart) / max(camera_fogEnd - camera_fogStart, 0.001000000047497451305389404296875f);
    float medium = (length(offset) - camera_vision.x) / max(camera_vision.y - camera_vision.x, 0.001000000047497451305389404296875f);
    return clamp(max(_distance, medium), 0.0f, 1.0f);
}

void frag_main()
{
    float4 texColor = skinTexture.Sample(_skinTexture_sampler, fragUV);
    if (texColor.w < 0.5f)
    {
        discard;
    }
    float diffuse = max(dot(normalize(fragNormal), float3(0.3837999999523162841796875f, 0.78450000286102294921875f, 0.48849999904632568359375f)), 0.0f);
    float sunFacing = max(dot(normalize(fragNormal), camera_sunDirection.xyz), 0.0f);
    float3 param = fragViewOffset;
    float3 param_1 = normalize(fragNormal);
    float param_2 = sunFacing;
    diffuse *= lerp(1.0f - camera_shadowParams.x, 1.0f, ShadowFactor(param, param_1, param_2));
    float brightness = 0.4000000059604644775390625f + (0.60000002384185791015625f * diffuse);
    float param_3 = fragLight.x;
    float param_4 = camera_lightFalloff;
    float skyBrightness = lerp(0.0500000007450580596923828125f, 1.0f, LightCurve(param_3, param_4) * camera_skyLightFactor);
    float3 param_5 = fragViewOffset;
    float param_6 = max(fragLight.y, DynamicLight(param_5));
    float param_7 = camera_lightFalloff;
    float blockBrightness = lerp(0.0500000007450580596923828125f, 1.0f, LightCurve(param_6, param_7));
    float param_8 = max(min(skyBrightness, 0.85000002384185791015625f), blockBrightness);
    float light = EffectLight(param_8);
    float _476;
    if (camera_lightingEnabled > 0.5f)
    {
        float param_9 = light;
        _476 = lerp(light, NotGamma(param_9), camera_brightnessFactor);
    }
    else
    {
        _476 = 1.0f;
    }
    light = _476;
    float3 shaded = ((texColor.xyz * fragTint) * brightness) * light;
    float3 finalColor = lerp(shaded, fragHurt.xyz, fragHurt.w.xxx);
    float3 param_10 = fragViewOffset;
    outColor = float4(lerp(finalColor, camera_fogColor.xyz, FogFactor(param_10).xxx), 1.0f);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    fragUV = stage_input.fragUV;
    fragNormal = stage_input.fragNormal;
    fragViewOffset = stage_input.fragViewOffset;
    fragLight = stage_input.fragLight;
    fragTint = stage_input.fragTint;
    fragHurt = stage_input.fragHurt;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
