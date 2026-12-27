#pragma once

#include <cstdint>
#include <unordered_map>

#include "render_core/rhi/buffer_resource.h"
#include "render_core/rhi/gpu_heap.h"
#include "render_core/rhi/image_resource.h"

#include "mizu_render_module.h"

namespace Mizu
{

class MIZU_RENDER_API RenderGraphResourceRegistry
{
  public:
    RenderGraphResourceRegistry() = default;

    RenderGraphResourceRegistry(const RenderGraphResourceRegistry&) = delete;
    RenderGraphResourceRegistry& operator=(const RenderGraphResourceRegistry&) = delete;

    RenderGraphResourceRegistry(RenderGraphResourceRegistry&&) = default;
    RenderGraphResourceRegistry& operator=(RenderGraphResourceRegistry&&) = default;

    BufferHandle create_buffer(const BufferDescription& desc, GpuHeapHandle heap, uint64_t offset);
    ImageHandle create_image(const ImageDescription& desc, GpuHeapHandle heap, uint64_t offset);

    void purge();
    void purge_heap(GpuHeapHandle heap);

  private:
    struct ResourceInfo
    {
        uint64_t frames_non_used = 0;
    };

    struct BufferResourceInfo : ResourceInfo
    {
        UniqueHandle<BufferResource> resource;
    };

    struct ImageResourceInfo : ResourceInfo
    {
        UniqueHandle<ImageResource> resource;
    };

    struct BufferCacheKey
    {
        // TODO: Not using BufferDescription because of name :/

        uint64_t size;
        uint32_t stride;
        BufferUsageBits usage;
        ResourceSharingMode sharing_mode;
        unsigned long queue_families;

        GpuHeapHandle heap;
        uint64_t offset;

        bool operator==(const BufferCacheKey&) const = default;
        size_t hash() const;
    };

    struct ImageCacheKey
    {
        // TODO: Not using ImageDescription because of name :/

        uint32_t width, height, depth;
        ImageType type;
        ImageFormat format;
        ImageUsageBits usage;
        ImageFlagBits flags;
        ResourceSharingMode sharing_mode;
        unsigned long queue_families;
        uint32_t num_mips;
        uint32_t num_layers;

        GpuHeapHandle heap;
        uint64_t offset;

        bool operator==(const ImageCacheKey&) const = default;
        size_t hash() const;
    };

    struct KeyHasher
    {
        template <typename KeyT>
        size_t operator()(const KeyT& key) const
        {
            return key.hash();
        }
    };

    std::unordered_map<BufferCacheKey, BufferResourceInfo, KeyHasher> m_buffer_cache;
    std::unordered_map<ImageCacheKey, ImageResourceInfo, KeyHasher> m_image_cache;
};

} // namespace Mizu
