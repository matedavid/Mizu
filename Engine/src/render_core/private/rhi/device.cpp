#include "render_core/rhi/device.h"

#include "base/debug/assert.h"
#include "base/platform/library.h"

#include "render_core/allocators/gpu_block_allocator.h"

namespace Mizu
{

static LibraryHandle s_library_handle{};

Device* Device::create(const DeviceCreationDescription& desc)
{
    MIZU_ASSERT(!s_library_handle.is_valid(), "Device already created");

    const char* dll_path = nullptr;

    switch (desc.api)
    {
    case GraphicsApi::Dx12:
#ifdef MIZU_RENDER_CORE_DX12_DLL_PATH
        dll_path = MIZU_RENDER_CORE_DX12_DLL_PATH;
#else
        MIZU_UNREACHABLE("DirectX12 RenderCore backend was requested but was not built in this configuration");
#endif
        break;
    case GraphicsApi::Vulkan:
#ifdef MIZU_RENDER_CORE_VULKAN_DLL_PATH
        dll_path = MIZU_RENDER_CORE_VULKAN_DLL_PATH;
#else
        MIZU_UNREACHABLE("Vulkan RenderCore backend was requested but was not built in this configuration");
#endif
        break;
    }

    MIZU_VERIFY(dll_path != nullptr, "Did not select library path");

    s_library_handle = load_library(dll_path);
    MIZU_VERIFY(s_library_handle.is_valid(), "Failed to load RenderCore library with path: {}", dll_path);

    create_rhi_device_func create_func =
        get_proc_address<create_rhi_device_func>(s_library_handle, "create_rhi_device");
    MIZU_VERIFY(create_func, "Failed to find create_rhi_device function on library with path: {}", dll_path);

    Device* device = create_func(desc);
    MIZU_ASSERT(device != nullptr, "Failed to create Rhi Device");

    GpuBlockAllocatorDescription default_allocator_desc{};
    default_allocator_desc.name = "DefaultGpuAllocator";
    device->m_default_allocator = std::make_unique<GpuBlockAllocator>(*device, default_allocator_desc);

    return device;
}

void Device::free()
{
    if (s_library_handle.is_valid())
    {
        free_library(s_library_handle);
        s_library_handle = {};
    }
}

// Needed here so that we can instantiate m_default_allocator without including the types' header on the .h
Device::Device() = default;

Device::~Device()
{
    MIZU_ASSERT(
        m_default_allocator == nullptr,
        "The backend device must call destroy_device_objects() before destroying the native device");
    MIZU_ASSERT(
        m_retire_queue.empty(),
        "The backend device must call destroy_device_objects() before destroying the native device");
}

void Device::collect_garbage()
{
    m_retire_queue.close_batch();
    m_retire_queue.collect(get_last_submitted_sync_points());
}

std::shared_ptr<BufferResource> Device::create_buffer(const BufferDescription& desc, HeapDomain domain) const
{
    return get_default_allocator().create_buffer(desc, domain);
}

std::shared_ptr<ImageResource> Device::create_image(const ImageDescription& desc, HeapDomain domain) const
{
    return get_default_allocator().create_image(desc, domain);
}

std::shared_ptr<DescriptorSet> Device::allocate_descriptor_set(
    std::span<const DescriptorItem> layout,
    DescriptorSetAllocationType type,
    uint32_t variable_count) const
{
    DescriptorSetLayoutDescription layout_desc{};
    layout_desc.layout = layout;
    layout_desc.vulkan_apply_binding_offsets = true;

    const DescriptorSetLayoutHandle handle = create_descriptor_set_layout(layout_desc);
    return allocate_descriptor_set(handle, type, variable_count);
}

GpuAllocator& Device::get_default_allocator() const
{
    MIZU_ASSERT(m_default_allocator != nullptr, "Default allocator is not available");
    return *m_default_allocator;
}

void Device::destroy_device_objects()
{
    // Flushed twice because the default allocator sits between two kinds of retired functions:
    // - The pending allocation releases call into the allocator, so they must run before it's destroyed
    // - Destroying the allocator destroys its heaps, which retire their memory, so they must be flushed again

    m_retire_queue.flush(get_last_submitted_sync_points());
    m_default_allocator.reset();
    m_retire_queue.flush(get_last_submitted_sync_points());
}

RetireQueue::SyncPoints Device::get_last_submitted_sync_points() const
{
    return RetireQueue::SyncPoints{
        get_queue(CommandBufferType::Graphics).get_last_submitted(),
        get_queue(CommandBufferType::Compute).get_last_submitted(),
        get_queue(CommandBufferType::Transfer).get_last_submitted(),
        get_sparse_queue().get_last_submitted(),
    };
}

} // namespace Mizu
