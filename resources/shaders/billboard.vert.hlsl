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
static float4 outFog;
static float4 inFog;

struct SPIRV_Cross_Input
{
    float4 inPositionSize : TEXCOORD0;
    float4 inColor : TEXCOORD1;
    float4 inUv : TEXCOORD2;
    float4 inParams : TEXCOORD3;
    float4 inFog : TEXCOORD4;
    uint gl_VertexIndex : SV_VertexID;
};

struct SPIRV_Cross_Output
{
    float2 outUv : TEXCOORD0;
    float4 outColor : TEXCOORD1;
    nointerpolation float outLayer : TEXCOORD2;
    nointerpolation float4 outFog : TEXCOORD3;
    float4 gl_Position : SV_Position;
};

void vert_main()
{
    float2 corner = _19[gl_VertexIndex];
    float _46;
    if (inParams.w > 0.0f)
    {
        _46 = inParams.w;
    }
    else
    {
        _46 = 1.0f;
    }
    float2 shaped = float2(corner.x, corner.y * _46);
    float s = sin(inParams.y);
    float c = cos(inParams.y);
    float2 rolled = float2((c * shaped.x) - (s * shaped.y), (s * shaped.x) + (c * shaped.y));
    float3 right = push_right.xyz;
    float3 up = push_up.xyz;
    float3 flatRight = float3(right.x, 0.0f, right.z);
    int constraint = int(inParams.z + 0.5f);
    if (constraint == 1)
    {
        float3 _122;
        if (length(flatRight) > 9.9999997473787516355514526367188e-05f)
        {
            _122 = normalize(flatRight);
        }
        else
        {
            _122 = float3(1.0f, 0.0f, 0.0f);
        }
        right = _122;
        up = float3(0.0f, 1.0f, 0.0f);
    }
    else
    {
        if (constraint == 2)
        {
            float3 _139;
            if (length(flatRight) > 9.9999997473787516355514526367188e-05f)
            {
                _139 = normalize(flatRight);
            }
            else
            {
                _139 = float3(1.0f, 0.0f, 0.0f);
            }
            right = _139;
            up = cross(float3(0.0f, 1.0f, 0.0f), right);
        }
    }
    float3 world = inPositionSize.xyz + (((right * rolled.x) + (up * rolled.y)) * (inPositionSize.w * 0.5f));
    gl_Position = mul(float4(world, 1.0f), push_viewProj);
    float2 t = (corner * 0.5f) + 0.5f.xx;
    outUv = float2(lerp(inUv.x, inUv.z, t.x), lerp(inUv.w, inUv.y, t.y));
    outColor = inColor;
    outLayer = inParams.x;
    outFog = inFog;
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    gl_VertexIndex = int(stage_input.gl_VertexIndex);
    inParams = stage_input.inParams;
    inPositionSize = stage_input.inPositionSize;
    inUv = stage_input.inUv;
    inColor = stage_input.inColor;
    inFog = stage_input.inFog;
    vert_main();
    SPIRV_Cross_Output stage_output;
    stage_output.gl_Position = gl_Position;
    stage_output.outUv = outUv;
    stage_output.outColor = outColor;
    stage_output.outLayer = outLayer;
    stage_output.outFog = outFog;
    return stage_output;
}
