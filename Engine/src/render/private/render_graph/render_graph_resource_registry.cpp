#include "render/render_graph/render_graph_resource_registry.h"

#include "base/debug/profiling.h"
#include "base/utils/hash.h"
#include "render_core/rhi/buffer_resource.h"
#include "render_core/rhi/device.h"
#include "render_core/rhi/image_resource.h"

#include "render/runtime/renderer.h"

namespace Mizu
{

static constexpr size_t MAX_FRAMES_NON_USED_BEFORE_PURGE = 20;

size_t RenderGraphResourceRegistry::BufferCacheKey::hash() const
{
    return hash_compute(size, stride, usage, sharing_mode, queue_families, heap, offset);
}

size_t RenderGraphResourceRegistry::ImageCacheKey::hash() const
{
    return hash_compute(
        width,
        height,
        depth,
        type,
        format,
        usage,
        flags,
        sharing_mode,
        queue_families,
        num_mips,
        num_layers,
        heap,
        offset);
}

std::shared_ptr<BufferResource> RenderGraphResourceRegistry::create_buffer(
    const BufferDescription& desc,
    GpuHeapHandle heap,
    uint64_t offset)
{
    const MemoryPlacement placement{.heap = heap, .offset = offset};
    const BufferCacheKey key{
        .size = desc.size,
        .stride = desc.stride,
        .usage = desc.usage,
        .sharing_mode = desc.sharing_mode,
        .queue_families = desc.queue_families.to_ulong(),
        .heap = placement.heap,
        .offset = placement.offset,
    };

    auto it = m_buffer_cache.find(key);
    if (it == m_buffer_cache.end())
    {
        BufferResourceInfo resource_info{};
        resource_info.frames_non_used = 0;
        resource_info.resource = g_render_device->create_buffer(desc, placement);

        it = m_buffer_cache.insert({key, resource_info}).first;
    }

    it->second.frames_non_used = 0;

    return it->second.resource;
}

std::shared_ptr<ImageResource> RenderGraphResourceRegistry::create_image(
    const ImageDescription& desc,
    GpuHeapHandle heap,
    uint64_t offset)
{
    const MemoryPlacement placement{.heap = heap, .offset = offset};
    const ImageCacheKey key{
        .width = desc.width,
        .height = desc.height,
        .depth = desc.depth,
        .type = desc.type,
        .format = desc.format,
        .usage = desc.usage,
        .flags = desc.flags,
        .sharing_mode = desc.sharing_mode,
        .queue_families = desc.queue_families.to_ulong(),
        .num_mips = desc.num_mips,
        .num_layers = desc.num_layers,
        .heap = placement.heap,
        .offset = placement.offset,
    };

    auto it = m_image_cache.find(key);
    if (it == m_image_cache.end())
    {
        ImageResourceInfo resource_info{};
        resource_info.frames_non_used = 0;
        resource_info.resource = g_render_device->create_image(desc, placement);

        it = m_image_cache.insert({key, resource_info}).first;
    }

    it->second.frames_non_used = 0;

    return it->second.resource;
}

template <typename CacheT, typename PredicateT>
static void purge_resources(CacheT& cache, const PredicateT& should_purge)
{
    for (auto it = cache.begin(); it != cache.end();)
    {
        const auto& [key, info] = *it;

        if (should_purge(key, info))
        {
            MIZU_ASSERT(
                info.resource.use_count() == 1,
                "Resource should only be owned by the registry when purged, but it has {} references",
                info.resource.use_count());

            // The cache entry is the last owner, erasing it retires the resource
            it = cache.erase(it);
            continue;
        }

        ++it;
    }
}

void RenderGraphResourceRegistry::purge()
{
    MIZU_PROFILE_SCOPED;

    const auto is_unused = [](const auto& /*key*/, const ResourceInfo& info) {
        return info.frames_non_used > MAX_FRAMES_NON_USED_BEFORE_PURGE;
    };

    purge_resources(m_buffer_cache, is_unused);
    purge_resources(m_image_cache, is_unused);

    for (auto& [key, info] : m_buffer_cache)
        info.frames_non_used += 1;
    for (auto& [key, info] : m_image_cache)
        info.frames_non_used += 1;
}

void RenderGraphResourceRegistry::purge_heap(GpuHeapHandle heap)
{
    MIZU_PROFILE_SCOPED;

    const auto is_in_heap = [heap](const auto& key, const ResourceInfo& /*info*/) {
        return key.heap == heap;
    };

    purge_resources(m_buffer_cache, is_in_heap);
    purge_resources(m_image_cache, is_in_heap);
}

void RenderGraphResourceRegistry::reset()
{
    MIZU_PROFILE_SCOPED;

    const auto always = [](const auto& /*key*/, const ResourceInfo& /*info*/) {
        return true;
    };

    purge_resources(m_buffer_cache, always);
    purge_resources(m_image_cache, always);
}

} // namespace Mizu
