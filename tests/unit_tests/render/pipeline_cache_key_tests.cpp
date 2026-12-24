#include <catch2/catch_all.hpp>

#include "render_core/rhi/handle_pool.h"
#include "render_core/rhi/retire_queue.h"

#include "render/scene/draw_list_system_types.h"
#include "render/systems/pipeline_cache.h"

using namespace Mizu;

static RayTracingPipelineKey::HitGroup hit_group(
    ShaderAssetHandle closest_hit,
    ShaderAssetHandle any_hit = {},
    ShaderAssetHandle intersection = {})
{
    return RayTracingPipelineKey::HitGroup{
        .closest_hit = closest_hit,
        .any_hit = any_hit,
        .intersection = intersection,
    };
}

TEST_CASE("RayTracingPipelineKey distinguishes hit group layouts", "[Render]")
{
    const ShaderAssetHandle a{1};
    const ShaderAssetHandle b{2};

    // Two hit groups with one closest hit each
    RayTracingPipelineKey two_groups{};
    two_groups.raygen = ShaderAssetHandle{10};
    two_groups.hit_groups.push_back(hit_group(a));
    two_groups.hit_groups.push_back(hit_group(b));

    // One hit group with the same shaders as closest hit and any hit
    RayTracingPipelineKey one_group{};
    one_group.raygen = ShaderAssetHandle{10};
    one_group.hit_groups.push_back(hit_group(a, b));

    REQUIRE(two_groups != one_group);

    // The same shader as closest hit or as intersection
    RayTracingPipelineKey closest_hit{};
    closest_hit.hit_groups.push_back(hit_group(a));

    RayTracingPipelineKey intersection{};
    intersection.hit_groups.push_back(hit_group({}, {}, a));

    REQUIRE(closest_hit != intersection);
}

TEST_CASE("FramebufferInfo distinguishes color and depth attachments", "[Render]")
{
    FramebufferInfo color_and_depth{};
    color_and_depth.color_attachments.push_back(ImageFormat::R8G8B8A8_SRGB);
    color_and_depth.depth_stencil_attachment = ImageFormat::D32_SFLOAT;

    FramebufferInfo color_only{};
    color_only.color_attachments.push_back(ImageFormat::R8G8B8A8_SRGB);
    color_only.color_attachments.push_back(ImageFormat::D32_SFLOAT);

    REQUIRE(color_and_depth != color_only);
    REQUIRE(color_and_depth.hash() != color_only.hash());

    FramebufferInfo copy = color_and_depth;
    REQUIRE(copy == color_and_depth);
    REQUIRE(copy.hash() == color_and_depth.hash());
}

TEST_CASE("GraphicsPipelineKey equal keys hash equally", "[Render]")
{
    GraphicsPipelineKey a{};
    a.vertex = ShaderAssetHandle{1};
    a.fragment = ShaderAssetHandle{2};
    a.raster.depth_bias.constant_factor = 0.0f;
    a.framebuffer.color_attachments.push_back(ImageFormat::R16G16B16A16_SFLOAT);

    GraphicsPipelineKey b = a;
    b.raster.depth_bias.constant_factor = -0.0f;

    REQUIRE(a == b);
    REQUIRE(a.hash() == b.hash());

    b.color_blend.attachments.push_back({});
    REQUIRE(a != b);
}

TEST_CASE("DrawListKey compares the full raster state", "[Render]")
{
    DrawListKey a{};
    DrawListKey b{};
    REQUIRE(a == b);
    REQUIRE(a.hash() == b.hash());

    b.raster_state.rasterization.cull_mode = RasterizationState::CullMode::None;
    REQUIRE(a != b);

    DrawListKey c{};
    c.targets.depth_stencil_attachment = ImageFormat::D32_SFLOAT;
    REQUIRE(a != c);
}

class TestPipeline : public Pipeline
{
  public:
    PipelineType get_pipeline_type() const override { return PipelineType::Compute; }
};

TEST_CASE("PipelineCache keeps the first pipeline and destroys the duplicate", "[Render]")
{
    RetireQueue retire_queue{};
    HandlePool<TestPipeline, Pipeline> pool{retire_queue};

    PipelineCache cache{};
    const ComputePipelineKey key{.compute = ShaderAssetHandle{1}};
    REQUIRE_FALSE(cache.find(key).is_valid());

    const PipelineHandle first = pool.create();
    const PipelineHandle duplicate = pool.create();

    REQUIRE(cache.insert(key, first) == first);
    REQUIRE(cache.insert(key, duplicate) == first);
    REQUIRE(cache.find(key) == first);

    REQUIRE(first.is_alive());
    REQUIRE_FALSE(duplicate.is_alive());
    REQUIRE(pool.get_live_count() == 1);

    cache.reset();
    REQUIRE_FALSE(first.is_alive());
    REQUIRE(pool.get_live_count() == 0);

    retire_queue.flush({});
}
