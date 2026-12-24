#pragma once

#include <memory>
#include <mutex>
#include <stack>
#include <vector>

#include "base/reflection/enum_traits.h"
#include "render_core/rhi/device.h"

#include "dx12_command_buffer.h"
#include "dx12_core.h"
#include "dx12_queue.h"
#include "dx12_resources.h"

namespace Mizu::Dx12
{

class Dx12Device : public Device
{
  public:
    Dx12Device(const DeviceCreationDescription& desc);
    ~Dx12Device() override;

    GraphicsApi get_api() const override { return GraphicsApi::Dx12; }
    const DeviceProperties& get_properties() const override { return m_properties; }

    bool is_queue_available(CommandBufferType type) const;
    Dx12Queue& get_native_queue(CommandBufferType type) const;

    Dx12CommandListAllocation allocate_command_list(CommandBufferType type);
    void free_command_list(const Dx12CommandListAllocation& allocation, CommandBufferType type);

    D3D12_FEATURE_DATA_D3D12_OPTIONS get_feature_data_options() const { return m_feature_data_options; }

    HRESULT check_feature_support(D3D12_FEATURE feature, void* data, UINT data_size) const;

    template <typename T>
    HRESULT check_feature_support(D3D12_FEATURE feature, T& data) const
    {
        return check_feature_support(feature, &data, sizeof(T));
    }

    ID3D12Device10* handle() const { return m_device; }

    // Operations

    void prepare_frame(uint32_t frame_in_flight_idx) override;
    void wait_idle() const override;

    Queue& get_queue(CommandBufferType type) const override;
    Queue& get_sparse_queue() const override
    {
        // Tiled resources support is reported per device, not per queue
        return *m_transfer_queue;
    }

    // Creation functions

    using Device::create_buffer;
    using Device::create_image;

    std::shared_ptr<BufferResource> create_buffer(const BufferDescription& desc, const MemoryPlacement& placement)
        const override;
    std::shared_ptr<ImageResource> create_image(const ImageDescription& desc, const MemoryPlacement& placement)
        const override;

    std::shared_ptr<BufferResource> create_sparse_buffer(const BufferDescription& desc) const override;
    std::shared_ptr<ImageResource> create_sparse_image(const ImageDescription& desc) const override;

    AccelerationStructureHandle create_acceleration_structure(const AccelerationStructureDescription& desc) override;

    std::shared_ptr<CommandBuffer> create_command_buffer(CommandBufferType type) const override;
    ShaderHandle create_shader(const ShaderDescription& desc) override;
    SamplerHandle create_sampler(const SamplerStateDescription& desc) override;

    PipelineHandle create_pipeline(const GraphicsPipelineDescription& desc) override;
    PipelineHandle create_pipeline(const ComputePipelineDescription& desc) override;
    PipelineHandle create_pipeline(const RayTracingPipelineDescription& desc) override;

    DescriptorSetLayoutHandle create_descriptor_set_layout(const DescriptorSetLayoutDescription& desc) const override;
    PipelineLayoutHandle create_pipeline_layout(const PipelineLayoutDescription& desc) const override;

    DescriptorSetHandle allocate_descriptor_set(
        DescriptorSetLayoutHandle layout,
        DescriptorSetAllocationType type,
        uint32_t variable_count = 0) override;

    FenceHandle create_fence(uint64_t initial_value = 0) override;

    SwapchainHandle create_swapchain(const SwapchainDescription& desc) override;

    GpuHeapHandle create_gpu_heap(const GpuHeapDescription& desc) override;

    Dx12Resources& get_resources() const { return *m_resources; }

    // Memory

    MemoryRequirements get_buffer_memory_requirements(const BufferDescription& desc) const override;
    MemoryRequirements get_image_memory_requirements(const ImageDescription& desc) const override;

    std::optional<MemoryTypeId> find_memory_type(const MemoryRequirements& reqs, HeapDomain domain) const override;

  private:
    IDXCoreAdapterFactory* m_factory = nullptr;
    ID3D12Device10* m_device = nullptr;
    IDXGIAdapter1* m_adapter = nullptr;

    uint32_t m_loaded_sdk_version = 0;

    DeviceProperties m_properties{};
    D3D12_FEATURE_DATA_D3D12_OPTIONS m_feature_data_options{};

    std::vector<std::unique_ptr<Dx12Queue>> m_queues;
    Dx12Queue* m_graphics_queue = nullptr;
    Dx12Queue* m_compute_queue = nullptr;
    Dx12Queue* m_transfer_queue = nullptr;

    std::unique_ptr<Dx12Resources> m_resources;

    meta::enum_array<CommandBufferType, std::stack<Dx12CommandListAllocation>> m_available_command_lists{};
    std::mutex m_available_command_lists_mutex;

    void create_queues();
    Dx12CommandListAllocation create_command_list_allocation(CommandBufferType type) const;
    void retrieve_device_capabilities();
};

} // namespace Mizu::Dx12
