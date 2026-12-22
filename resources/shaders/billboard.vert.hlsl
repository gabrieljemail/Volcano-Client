static const float2 _19[6] = { (-1.0f).xx, float2(1.0f, -1.0f), 1.0f.xx, (-1.0f).xx, 1.0f.xx, float2(-1.0f, 1.0f) };

cbuffer Push
{
    row_major float4x4 push_viewProj : packoffset(c0);
    float4 push_right : packoffset(c4);
    float4 push_up : packoffset(c5);
};


static float4 gl_Position;
static int gl_VertexIndex;
static float4 inParams;
static float4 inPositionSize;
static float2 outUv;
static float4 inUv;
static float4 outColor;
static float4 inColor;
static float outLayer;

struct SPIRV_Cross_Input
{
    float4 inPositionSize : TEXCOORD0;
    float4 inColor : TEXCOORD1;
    float4 inUv : TEXCOORD2;
    float4 inParams : TEXCOORD3;
    uint gl_VertexIndex : SV_VertexID;
};

struct SPIRV_Cross_Output
{
    float2 outUv : TEXCOORD0;
    float4 outColor : TEXCOORD1;
    nointerpolation float outLayer : TEXCOORD2;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    float2 corner = _19[gl_VertexIndex];
    float s = sin(inParams.y);
    float c = cos(inParams.y);
    float2 rolled = float2((c * corner.x) - (s * corner.y), (s * corner.x) + (c * corner.y));
    float3 right = push_right.xyz;
    float3 up = push_up.xyz;
    float3 flatRight = float3(right.x, 0.0f, right.z);
    int constraint = int(inParams.z + 0.5f);
    if (constraint == 1)
    {
        float3 _104;
        if (length(flatRight) > 9.9999997473787516355514526367188e-05f)
        {
            _104 = normalize(flatRight);
        }
        else
        {
            _104 = float3(1.0f, 0.0f, 0.0f);
        }
        right = _104;
        up = float3(0.0f, 1.0f, 0.0f);
    }
    else
    {
        if (constraint == 2)
        {
            float3 _121;
            if (length(flatRight) > 9.9999997473787516355514526367188e-05f)
            {
                _121 = normalize(flatRight);
            }
            else
            {
                _121 = float3(1.0f, 0.0f, 0.0f);
            }
            right = _121;
            up = cross(float3(0.0f, 1.0f, 0.0f), right);
        }
    }
    float3 world = inPositionSize.xyz + (((right * rolled.x) + (up * rolled.y)) * (inPositionSize.w * 0.5f));
    gl_Position = mul(float4(world, 1.0f), push_viewProj);
    float2 t = (corner * 0.5f) + 0.5f.xx;
    outUv = float2(lerp(inUv.x, inUv.z, t.x), lerp(inUv.w, inUv.y, t.y));
    outColor = inColor;
    outLayer = inParams.x;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    gl_VertexIndex = int(stage_input.gl_VertexIndex);
    inParams = stage_input.inParams;
    inPositionSize = stage_input.inPositionSize;
    inUv = stage_input.inUv;
    inColor = stage_input.inColor;
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.outUv = outUv;
    stage_output.outColor = outColor;
    stage_output.outLayer = outLayer;
    return stage_output;
}
