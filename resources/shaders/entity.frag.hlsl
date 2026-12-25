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


static float3 fragNormal;
static float4 fragColor;
static float4 fragHurt;
static float4 outColor;
static float3 fragViewOffset;

struct SPIRV_Cross_Input
{
    float3 fragNormal : TEXCOORD0;
    float4 fragColor : TEXCOORD1;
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
    float diffuse = max(dot(normalize(fragNormal), float3(0.3837999999523162841796875f, 0.78450000286102294921875f, 0.48849999904632568359375f)), 0.0f);
    float brightness = 0.4000000059604644775390625f + (0.60000002384185791015625f * diffuse);
    float3 shaded = fragColor.xyz * brightness;
    float3 finalColor = lerp(shaded, fragHurt.xyz, fragHurt.w.xxx);
    float3 param = fragViewOffset;
    outColor = float4(lerp(finalColor, camera_fogColor.xyz, FogFactor(param).xxx), fragColor.w);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    fragNormal = stage_input.fragNormal;
    fragColor = stage_input.fragColor;
    fragHurt = stage_input.fragHurt;
    fragViewOffset = stage_input.fragViewOffset;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.outColor = outColor;
    return stage_output;
}
