#pragma once

#include "base/debug/assert.h"
#include "render_core/rhi/handle_pool.h"

#include "dx12_acceleration_structure.h"
#include "dx12_buffer_resource.h"
#include "dx12_command_buffer.h"
#include "dx12_descriptors.h"
#include "dx12_gpu_heap.h"
#include "dx12_image_resource.h"
#include "dx12_pipeline.h"
#include "dx12_sampler_state.h"
#include "dx12_shader.h"
#include "dx12_swapchain.h"
#include "dx12_synchronization.h"

namespace Mizu::Dx12
{

struct Dx12Resources
{
    // NOTE: Order matters, destruction (reverse order) must destroy last the resources that are used by other pools
    // e.g. AccelerationStructure uses Buffer
    HandlePool<Dx12Fence, Fence> fences;
    HandlePool<Dx12GpuHeap, GpuHeap> gpu_heaps;
    HandlePool<Dx12BufferResource, BufferResource> buffers;
    HandlePool<Dx12ImageResource, ImageResource> images;
    HandlePool<Dx12SamplerState, SamplerState> samplers;
    HandlePool<Dx12Shader, Shader> shaders;
    HandlePool<Dx12AccelerationStructure, AccelerationStructure> acceleration_structures;
    HandlePool<Dx12Pipeline, Pipeline> pipelines;
    HandlePool<Dx12Swapchain, Swapchain> swapchains;
    HandlePool<Dx12CommandBuffer, CommandBuffer> command_buffers;
    HandlePool<Dx12DescriptorSet, DescriptorSet> descriptors;
    TransientHandlePool<Dx12DescriptorSet, DescriptorSet> transient_descriptors;

    Dx12Resources(RetireQueue& retire_queue)
        : fences(retire_queue)
        , gpu_heaps(retire_queue)
        , buffers(retire_queue)
        , images(retire_queue)
        , samplers(retire_queue)
        , shaders(retire_queue)
        , acceleration_structures(retire_queue)
        , pipelines(retire_queue)
        , swapchains(retire_queue)
        , command_buffers(retire_queue)
        , descriptors(retire_queue)
        , transient_descriptors(Dx12DescriptorManager::MAX_TRANSIENT_DESCRIPTOR_SETS)
    {
    }

    ~Dx12Resources()
    {
        check_leaks(descriptors, "descriptors");
        check_leaks(command_buffers, "command_buffers");
        check_leaks(swapchains, "swapchains");
        check_leaks(pipelines, "pipelines");
        check_leaks(acceleration_structures, "acceleration_structures");
        check_leaks(shaders, "shaders");
        check_leaks(samplers, "samplers");
        check_leaks(images, "images");
        check_leaks(buffers, "buffers");
        check_leaks(gpu_heaps, "gpu_heaps");
        check_leaks(fences, "fences");
    }

    Dx12Fence& get(FenceHandle handle) { return fences.get(handle); }
    Dx12GpuHeap& get(GpuHeapHandle handle) { return gpu_heaps.get(handle); }
    Dx12BufferResource& get(BufferHandle handle) { return buffers.get(handle); }
    Dx12ImageResource& get(ImageHandle handle) { return images.get(handle); }
    Dx12SamplerState& get(SamplerHandle handle) { return samplers.get(handle); }
    Dx12Shader& get(ShaderHandle handle) { return shaders.get(handle); }
    Dx12AccelerationStructure& get(AccelerationStructureHandle handle) { return acceleration_structures.get(handle); }
    Dx12Pipeline& get(PipelineHandle handle) { return pipelines.get(handle); }
    Dx12Swapchain& get(SwapchainHandle handle) { return swapchains.get(handle); }
    Dx12CommandBuffer& get(CommandBufferHandle handle) { return command_buffers.get(handle); }
    Dx12DescriptorSet& get(DescriptorSetHandle handle) { return static_cast<Dx12DescriptorSet&>(*handle.operator->()); }

  private:
    template <typename PoolT>
    static void check_leaks(const PoolT& pool, std::string_view name)
    {
        const uint32_t live_count = pool.get_live_count();
        MIZU_ASSERT(live_count == 0, "{} {} were not destroyed before destroying the device", live_count, name);
    }
};

} // namespace Mizu::Dx12
