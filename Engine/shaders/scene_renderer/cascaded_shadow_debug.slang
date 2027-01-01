#include "base/base.slang"
#include "base/descriptor_bindings.slang"
#include "base/utils.slang"
#include "scene_renderer/cascaded_shadows.slang"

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

MIZU_VK_BINDING_CBV(0, 0)
ConstantBuffer<CascadedShadowInfo> g_cascaded_shadow_info : register(b0, space0);
MIZU_VK_BINDING_CBV(1, 0)
ConstantBuffer<CameraInfo> g_camera_info : register(b1, space0);

MIZU_VK_BINDING_SRV(0, 0)
Texture2D<float> g_depth : register(t0, space0);
MIZU_VK_BINDING_SRV(1, 0)
StructuredBuffer<float> g_cascade_splits : register(t1, space0);
MIZU_VK_BINDING_SRV(2, 0)
Texture2D<float> g_cascaded_shadow_atlas : register(t2, space0);

static const uint32_t NUM_CASCADE_COLORS = 6;
static const float3 CASCADE_COLORS[NUM_CASCADE_COLORS] = {
    float3(1.0f, 0.1f, 0.1f),
    float3(0.1f, 1.0f, 0.1f),
    float3(0.1f, 0.2f, 1.0f),
    float3(1.0f, 0.9f, 0.1f),
    float3(1.0f, 0.1f, 1.0f),
    float3(0.1f, 1.0f, 1.0f),
};

static const float CASCADE_LIMITS_ALPHA = 0.25f;
static const float ATLAS_COLOR_AMOUNT = 0.25f;

float load_texture(Texture2D<float> texture, float2 uv)
{
    uint32_t width, height;
    texture.GetDimensions(width, height);

    return texture.Load(int3(int2(uv * float2(width, height)), 0));
}

[shader("fragment")]
float4 fs_cascade_limits(VertexOutput input) : SV_Target0
{
    uint32_t num_cascades = g_cascaded_shadow_info.num_cascades;

    float depth = load_texture(g_depth, input.uv);
    if (depth >= 1.0f)
        discard;

    float position_vs_z = view_space_position_from_depth(input.uv, depth, g_camera_info.inverse_proj).z;
    if (position_vs_z < g_cascade_splits[num_cascades - 1])
        discard;

    uint32_t cascade_idx = get_cascade_idx(position_vs_z, g_cascade_splits, num_cascades);
    return float4(CASCADE_COLORS[cascade_idx % NUM_CASCADE_COLORS], CASCADE_LIMITS_ALPHA);
}

[shader("fragment")]
float4 fs_atlas(VertexOutput input) : SV_Target0
{
    float depth = load_texture(g_cascaded_shadow_atlas, input.uv);

    uint32_t cascade_idx = uint32_t(input.uv.x * float(g_cascaded_shadow_info.num_cascades));
    float3 cascade_color = CASCADE_COLORS[cascade_idx % NUM_CASCADE_COLORS];

    return float4(lerp(float3(depth), cascade_color, ATLAS_COLOR_AMOUNT), 1.0f);
}
