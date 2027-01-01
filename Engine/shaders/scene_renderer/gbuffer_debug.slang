#include "base/descriptor_bindings.slang"
#include "base/utils.slang"

struct VertexInput
{
    float3 position : POSITION;
    float2 tex_coord : TEXCOORD0;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vs_main(VertexInput input)
{
    VertexOutput output;
    output.position = float4(input.position, 1.0f);
    output.uv = input.tex_coord;
    return output;
}

MIZU_VK_BINDING_SRV(0, 0)
Texture2D<float2> g_gbuffer0 : register(t0, space0);
MIZU_VK_BINDING_SRV(1, 0)
Texture2D<float4> g_gbuffer1 : register(t1, space0);
MIZU_VK_BINDING_SRV(2, 0)
Texture2D<float4> g_gbuffer2 : register(t2, space0);

struct PushConstant
{
    uint32_t gbuffer_idx;
};

[push_constant]
PushConstant push_constant;

[shader("fragment")]
float4 fs_main(VertexOutput input) : SV_Target0
{
    uint32_t width, height;
    g_gbuffer0.GetDimensions(width, height);

    int3 coord = int3(int2(input.uv * float2(width, height)), 0);

    float3 color = float3(0.0f);
    switch (push_constant.gbuffer_idx)
    {
    case 0:
        color = decode_normal_spherical(g_gbuffer0.Load(coord)) * 0.5f + 0.5f;
        break;
    case 1:
        color = g_gbuffer1.Load(coord).rgb;
        break;
    case 2:
        color = g_gbuffer2.Load(coord).rgb;
        break;
    }

    return float4(color, 1.0f);
}
