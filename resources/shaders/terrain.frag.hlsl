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

Texture2DArray<float4> textureArray : register(t0);
SamplerState _textureArray_sampler : register(s0);

static float4 fragSpecular;
static float fragSkyLight;
static float2 fragUV;
static uint fragLayer;
static uint fragBiomeTinted;
static float3 fragTint;
static float fragBlockLight;
static float3 fragViewOffset;
static float fragAOMultiplier;
static float fragFaceShade;
static float4 outColor;
static float fragChunkFade;

struct SPIRV_Cross_Input
{
    float2 fragUV : TEXCOORD0;
    nointerpolation uint fragLayer : TEXCOORD1;
    float fragSkyLight : TEXCOORD2;
    nointerpolation uint fragBiomeTinted : TEXCOORD3;
    float fragBlockLight : TEXCOORD4;
    float fragAOMultiplier : TEXCOORD5;
    float fragFaceShade : TEXCOORD6;
    float3 fragViewOffset : TEXCOORD7;
    float fragChunkFade : TEXCOORD8;
    nointerpolation float4 fragSpecular : TEXCOORD9;
    float3 fragTint : TEXCOORD10;
};

struct SPIRV_Cross_Output
{
    float4 outColor : SV_Target0;
};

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

float3 Specular(float3 viewOffset)
{
    float shininess = fragSpecular.w;
    bool _177 = shininess <= 0.0f;
    bool _185;
    if (!_177)
    {
        _185 = camera_specularStrength <= 0.0f;
    }
    else
    {
        _185 = _177;
    }
    bool _194;
    if (!_185)
    {
        _194 = camera_lightingEnabled < 0.5f;
    }
    else
    {
        _194 = _185;
    }
    if (_194)
    {
        return 0.0f.xxx;
    }
    float3 sun = camera_sunDirection.xyz;
    float day = smoothstep(-0.0500000007450580596923828125f, 0.1500000059604644775390625f, sun.y);
    float3 lightDir = normalize(lerp(-sun, sun, day.xxx));
    float intensity = lerp(0.20000000298023223876953125f, 1.0f, day);
    float3 normal = fragSpecular.xyz;
    float3 viewDir = normalize(-viewOffset);
    float3 halfway = normalize(lightDir + viewDir);
    float facing = max(dot(normal, lightDir), 0.0f);
    float highlight = pow(max(dot(normal, halfway), 0.0f), lerp(8.0f, 128.0f, shininess));
    float sky = fragSkyLight * fragSkyLight;
    return (((((1.0f.xxx * highlight) * facing) * sky) * intensity) * lerp(0.1500000059604644775390625f, 1.0f, shininess)) * camera_specularStrength;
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
    float4 texColor = textureArray.Sample(_textureArray_sampler, float3(fragUV, float(fragLayer)));
    float3 tint = 1.0f.xxx;
    if (fragBiomeTinted == 7u)
    {
        float mask = clamp((texColor.w - 0.5f) * 2.0f, 0.0f, 1.0f);
        tint = lerp(1.0f.xxx, fragTint, mask.xxx);
        texColor.w = 1.0f;
    }
    else
    {
        if (fragBiomeTinted != 0u)
        {
            tint = fragTint;
        }
    }
    if (texColor.w < 0.5f)
    {
        discard;
    }
    float skyLevel = fragSkyLight;
    float param = skyLevel;
    float param_1 = camera_lightFalloff;
    float skyBrightness = lerp(0.0500000007450580596923828125f, 1.0f, LightCurve(param, param_1) * camera_skyLightFactor);
    float3 param_2 = fragViewOffset;
    float param_3 = max(fragBlockLight, DynamicLight(param_2));
    float param_4 = camera_lightFalloff;
    float blockBrightness = lerp(0.0500000007450580596923828125f, 1.0f, LightCurve(param_3, param_4));
    float ambient = min(skyBrightness, 0.85000002384185791015625f);
    float param_5 = max(ambient, blockBrightness);
    float light = EffectLight(param_5);
    light *= fragAOMultiplier;
    float _368;
    if (camera_lightingEnabled > 0.5f)
    {
        float param_6 = light;
        _368 = lerp(light, NotGamma(param_6), camera_brightnessFactor);
    }
    else
    {
        _368 = 1.0f;
    }
    light = _368;
    float3 param_7 = fragViewOffset;
    float3 color = (((texColor.xyz * tint) * light) * fragFaceShade) + Specular(param_7);
    float3 param_8 = fragViewOffset;
    float3 foggedColor = lerp(color, camera_fogColor.xyz, FogFactor(param_8).xxx);
    outColor = float4(lerp(camera_fogColor.xyz, foggedColor, fragChunkFade.xxx), texColor.w);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    fragSpecular = stage_input.fragSpecular;
    fragSkyLight = stage_input.fragSkyLight;
    fragUV = stage_input.fragUV;
    fragLayer = stage_input.fragLayer;
    fragBiomeTinted = stage_input.fragBiomeTinted;
    fragTint = stage_input.fragTint;
    fragBlockLight = stage_input.fragBlockLight;
    fragViewOffset = stage_input.fragViewOffset;
    fragAOMultiplier = stage_input.fragAOMultiplier;
    fragFaceShade = stage_input.fragFaceShade;
    fragChunkFade = stage_input.fragChunkFade;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
