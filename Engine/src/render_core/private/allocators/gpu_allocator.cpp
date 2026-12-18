#include "render_core/allocators/gpu_allocator.h"

#include "base/debug/assert.h"

#include "render_core/rhi/device.h"

namespace Mizu
{

std::shared_ptr<BufferResource> GpuAllocator::create_buffer(const BufferDescription& desc, HeapDomain domain)
{
    const MemoryRequirements reqs = m_device.get_buffer_memory_requirements(desc);

    const std::optional<GpuAllocation> allocation = allocate(reqs, domain, GpuResourceKind::Buffer);
    MIZU_ASSERT(allocation.has_value(), "Failed to allocate memory for buffer '{}'", desc.name);

    return wrap_allocated(m_device.create_buffer(desc, allocation->placement), *allocation);
}

std::shared_ptr<ImageResource> GpuAllocator::create_image(const ImageDescription& desc, HeapDomain domain)
{
    const MemoryRequirements reqs = m_device.get_image_memory_requirements(desc);

    const std::optional<GpuAllocation> allocation = allocate(reqs, domain, GpuResourceKind::Image);
    MIZU_ASSERT(allocation.has_value(), "Failed to allocate memory for image '{}'", desc.name);

    return wrap_allocated(m_device.create_image(desc, allocation->placement), *allocation);
}

template <typename ResourceT>
std::shared_ptr<ResourceT> GpuAllocator::wrap_allocated(
    std::shared_ptr<ResourceT> resource,
    const GpuAllocation& allocation)
{
    ResourceT* raw = resource.get();
    return std::shared_ptr<ResourceT>(raw, [this, resource = std::move(resource), allocation](ResourceT*) mutable {
        resource.reset();
        m_device.retire([this, allocation]() { release(allocation); });
    });
}

} // namespace Mizu
