cbuffer Push
{
    float2 push_scale : packoffset(c0);
    float2 push_translate : packoffset(c0.z);
};


static float4 gl_Position;
static float4 fragColor;
static float4 inColor;
static float2 inPosition;

struct SPIRV_Cross_Input
{
    float2 inPosition : TEXCOORD0;
    float4 inColor : TEXCOORD1;
};

struct SPIRV_Cross_Output
{
    float4 fragColor : TEXCOORD0;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    fragColor = inColor;
    gl_Position = float4((inPosition * push_scale) + push_translate, 0.0f, 1.0f);
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    inColor = stage_input.inColor;
    inPosition = stage_input.inPosition;
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.fragColor = fragColor;
    return stage_output;
}
