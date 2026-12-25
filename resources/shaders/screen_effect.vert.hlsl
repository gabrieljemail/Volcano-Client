static const int _16[6] = { 0, 1, 2, 0, 2, 3 };

cbuffer Push
{
    float4 push_corners[4] : packoffset(c0);
    float4 push_uvs[2] : packoffset(c4);
    float4 push_color : packoffset(c6);
};


static float4 gl_Position;
static int gl_VertexIndex;
static float2 outUv;
static float4 outColor;

struct SPIRV_Cross_Input
{
    uint gl_VertexIndex : SV_VertexID;
};

struct SPIRV_Cross_Output
{
    float2 outUv : TEXCOORD0;
    nointerpolation float4 outColor : TEXCOORD1;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    int corner = _16[gl_VertexIndex];
    float4 position = push_corners[corner];
    gl_Position = float4(position.xy, position.z * 0.5f, position.z);
    float4 pair = push_uvs[corner / 2];
    float2 _71;
    if ((corner % 2) == 0)
    {
        _71 = pair.xy;
    }
    else
    {
        _71 = pair.zw;
    }
    outUv = _71;
    outColor = push_color;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    gl_VertexIndex = int(stage_input.gl_VertexIndex);
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.outUv = outUv;
    stage_output.outColor = outColor;
    return stage_output;
}
