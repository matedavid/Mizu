#pragma once

#include <memory>
#include <mutex>
#include <unordered_map>

#include "asset/asset_handle.h"
#include "base/containers/inplace_vector.h"
#include "base/utils/hash.h"
#include "render_core/rhi/pipeline.h"
#include "shader/shader_declaration.h"

#include "mizu_render_module.h"

namespace Mizu
{

struct GraphicsPipelineKey
{
    ShaderAssetHandle vertex;
    ShaderAssetHandle fragment;

    RasterizationState raster;
    DepthStencilState depth_stencil;
    ColorBlendState color_blend;
    FramebufferInfo framebuffer;

    bool operator==(const GraphicsPipelineKey&) const = default;
    size_t hash() const
    {
        return hash_compute(
            vertex, fragment, raster.hash(), depth_stencil.hash(), color_blend.hash(), framebuffer.hash());
    }
};

struct ComputePipelineKey
{
    ShaderAssetHandle compute;

    bool operator==(const ComputePipelineKey&) const = default;
    size_t hash() const { return hash_compute(compute); }
};

struct RayTracingPipelineKey
{
    static constexpr size_t MAX_SHADERS = RayTracingPipelineDescription::MAX_VARIABLE_NUM_SHADERS;

    struct HitGroup
    {
        ShaderAssetHandle closest_hit;
        ShaderAssetHandle any_hit;
        ShaderAssetHandle intersection;

        bool operator==(const HitGroup&) const = default;
    };

    ShaderAssetHandle raygen;
    inplace_vector<ShaderAssetHandle, MAX_SHADERS> miss;
    inplace_vector<HitGroup, MAX_SHADERS> hit_groups;
    uint32_t max_ray_recursion_depth = 0;

    bool operator==(const RayTracingPipelineKey&) const = default;
    size_t hash() const
    {
        size_t h = hash_compute(raygen, max_ray_recursion_depth, miss.size(), hit_groups.size());

        for (const ShaderAssetHandle& m : miss)
        {
            hash_combine(h, m);
        }

        for (const HitGroup& hg : hit_groups)
        {
            hash_combine(h, hg.closest_hit, hg.any_hit, hg.intersection);
        }

        return h;
    }
};

class MIZU_RENDER_API PipelineCache
{
  public:
    static PipelineCache& get();

    void reset();

    std::shared_ptr<Pipeline> insert(const GraphicsPipelineKey& key, std::shared_ptr<Pipeline> pipeline);
    std::shared_ptr<Pipeline> insert(const ComputePipelineKey& key, std::shared_ptr<Pipeline> pipeline);
    std::shared_ptr<Pipeline> insert(const RayTracingPipelineKey& key, std::shared_ptr<Pipeline> pipeline);

    std::shared_ptr<Pipeline> find(const GraphicsPipelineKey& key) const;
    std::shared_ptr<Pipeline> find(const ComputePipelineKey& key) const;
    std::shared_ptr<Pipeline> find(const RayTracingPipelineKey& key) const;

  private:
    struct KeyHasher
    {
        template <typename KeyT>
        size_t operator()(const KeyT& key) const
        {
            return key.hash();
        }
    };

    template <typename KeyT>
    using CacheMap = std::unordered_map<KeyT, std::shared_ptr<Pipeline>, KeyHasher>;

    mutable std::mutex m_mutex;
    CacheMap<GraphicsPipelineKey> m_graphics_cache;
    CacheMap<ComputePipelineKey> m_compute_cache;
    CacheMap<RayTracingPipelineKey> m_ray_tracing_cache;
};

MIZU_RENDER_API std::shared_ptr<Pipeline> get_graphics_pipeline(
    const ShaderDeclaration& vertex,
    const ShaderDeclaration& fragment,
    const RasterizationState& raster,
    const DepthStencilState& depth_stencil,
    const ColorBlendState& color_blend,
    const FramebufferInfo& framebuffer_info);
MIZU_RENDER_API std::shared_ptr<Pipeline> get_graphics_pipeline(
    const ShaderInstance& vertex,
    const ShaderInstance& fragment,
    const RasterizationState& raster,
    const DepthStencilState& depth_stencil,
    const ColorBlendState& color_blend,
    const FramebufferInfo& framebuffer_info);
MIZU_RENDER_API std::shared_ptr<Pipeline> get_graphics_pipeline(
    ShaderAssetHandle vertex,
    ShaderAssetHandle fragment,
    const RasterizationState& raster,
    const DepthStencilState& depth_stencil,
    const ColorBlendState& color_blend,
    const FramebufferInfo& framebuffer_info);

MIZU_RENDER_API std::shared_ptr<Pipeline> get_compute_pipeline(const ShaderDeclaration& compute);
MIZU_RENDER_API std::shared_ptr<Pipeline> get_compute_pipeline(const ShaderInstance& compute);

// using RtxShaderDeclarations =
//     inplace_vector<ShaderDeclaration, RayTracingPipelineDescription::MAX_VARIABLE_NUM_SHADERS>;

struct ShaderHitGroupInstance
{
    std::optional<ShaderInstance> closest_hit = std::nullopt;
    std::optional<ShaderInstance> any_hit = std::nullopt;
    std::optional<ShaderInstance> intersection = std::nullopt;
};

using ShaderInstances = inplace_vector<ShaderInstance, RayTracingPipelineDescription::MAX_VARIABLE_NUM_SHADERS>;
using ShaderHitGroupInstances =
    inplace_vector<ShaderHitGroupInstance, RayTracingPipelineDescription::MAX_VARIABLE_NUM_SHADERS>;

// std::shared_ptr<Pipeline> get_ray_tracing_pipeline(
//     const ShaderDeclaration& raygen,
//     const RtxShaderDeclarations& miss,
//     const RtxShaderDeclarations& closest_hit,
//     uint32_t max_ray_recursion_depth);
MIZU_RENDER_API std::shared_ptr<Pipeline> get_ray_tracing_pipeline(
    const ShaderInstance& raygen,
    const ShaderInstances& miss,
    const ShaderHitGroupInstances& hit_groups,
    uint32_t max_ray_recursion_depth);

} // namespace Mizu
