#include "base/descriptor_bindings.slang"
#include "scene_renderer/light_culling_common.slang"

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
ConstantBuffer<LightCullingInfo> g_light_culling_info : register(b0, space0);

MIZU_VK_BINDING_SRV(0, 0)
StructuredBuffer<uint16_t> g_tile_visible_lights : register(t0, space0);

struct PushConstant
{
    uint32_t heatmap_max_lights;
};

[push_constant]
PushConstant push_constant;

static const float4 GRID_COLOR = float4(0.0f, 0.0f, 0.0f, 0.4f);
static const float4 FULL_TILE_COLOR = float4(1.0f, 0.0f, 1.0f, 0.8f);
static const float3 HEATMAP_COLOR = float3(1.0f, 0.05f, 0.0f);
static const float HEATMAP_MIN_ALPHA = 0.1f;
static const float HEATMAP_MAX_ALPHA = 0.8f;

uint32_t get_tile_light_count(uint32_t tile_idx)
{
    uint32_t offset = tile_idx * MAX_LIGHTS_PER_TILE;

    for (uint32_t i = 0; i < MAX_LIGHTS_PER_TILE; ++i)
    {
        if (g_tile_visible_lights[offset + i] == INVALID_TILE_VISIBLE_LIGHT)
            return i;
    }

    return MAX_LIGHTS_PER_TILE;
}

[shader("fragment")]
float4 fs_main(VertexOutput input) : SV_Target0
{
    uint2 pixel = uint2(input.position.xy);
    if (any(pixel % TILE_SIZE == 0))
        return GRID_COLOR;

    uint2 tile = pixel / TILE_SIZE;
    uint32_t light_count = get_tile_light_count(tile.y * g_light_culling_info.num_tiles.x + tile.x);

    if (light_count == 0)
        discard;

    if (light_count == MAX_LIGHTS_PER_TILE)
        return FULL_TILE_COLOR;

    float intensity = saturate(float(light_count) / float(push_constant.heatmap_max_lights));
    return float4(HEATMAP_COLOR, lerp(HEATMAP_MIN_ALPHA, HEATMAP_MAX_ALPHA, intensity));
}
