#pragma once

#include <cstdint>
#include <memory>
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
    RenderGraphResourceRegistry(bool deferred_deletion = true);

    std::shared_ptr<BufferResource> create_buffer(
        const BufferDescription& desc,
        const std::shared_ptr<GpuHeap>& heap,
        uint64_t offset);
    std::shared_ptr<ImageResource> create_image(
        const ImageDescription& desc,
        const std::shared_ptr<GpuHeap>& heap,
        uint64_t offset);

    void purge();
    void reset();

  private:
    bool m_deferred_deletion = true;

    struct ResourceInfo
    {
        std::shared_ptr<GpuHeap> heap;
        uint64_t frames_non_used = 0;
    };

    struct BufferResourceInfo : ResourceInfo
    {
        std::shared_ptr<BufferResource> resource;
    };

    struct ImageResourceInfo : ResourceInfo
    {
        std::shared_ptr<ImageResource> resource;
    };

    struct BufferCacheKey
    {
        uint64_t size;
        uint32_t stride;
        BufferUsageBits usage;
        ResourceSharingMode sharing_mode;
        unsigned long queue_families;
        const GpuHeap* heap;
        uint64_t offset;

        bool operator==(const BufferCacheKey&) const = default;
        size_t hash() const;
    };

    struct ImageCacheKey
    {
        uint32_t width, height, depth;
        ImageType type;
        ImageFormat format;
        ImageUsageBits usage;
        ImageFlagBits flags;
        ResourceSharingMode sharing_mode;
        unsigned long queue_families;
        uint32_t num_mips;
        uint32_t num_layers;
        const GpuHeap* heap;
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
