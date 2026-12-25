#pragma once

#include "base/debug/assert.h"
#include "render_core/rhi/handle_pool.h"

#include "vulkan_acceleration_structure.h"
#include "vulkan_buffer_resource.h"
#include "vulkan_command_buffer.h"
#include "vulkan_descriptors.h"
#include "vulkan_gpu_heap.h"
#include "vulkan_image_resource.h"
#include "vulkan_pipeline.h"
#include "vulkan_sampler_state.h"
#include "vulkan_shader.h"
#include "vulkan_swapchain.h"
#include "vulkan_synchronization.h"

namespace Mizu::Vulkan
{

struct VulkanResources
{
    // NOTE: Order matters, destruction (reverse order) must destroy last the resources that are used by other pools
    // e.g. AccelerationStructure uses Buffer, Swapchain uses Fence
    HandlePool<VulkanFence, Fence> fences;
    HandlePool<VulkanGpuHeap, GpuHeap> gpu_heaps;
    HandlePool<VulkanBufferResource, BufferResource> buffers;
    HandlePool<VulkanImageResource, ImageResource> images;
    HandlePool<VulkanSamplerState, SamplerState> samplers;
    HandlePool<VulkanShader, Shader> shaders;
    HandlePool<VulkanAccelerationStructure, AccelerationStructure> acceleration_structures;
    HandlePool<VulkanPipeline, Pipeline> pipelines;
    HandlePool<VulkanSwapchain, Swapchain> swapchains;
    HandlePool<VulkanCommandBuffer, CommandBuffer> command_buffers;
    HandlePool<VulkanDescriptorSet, DescriptorSet> descriptors;
    TransientHandlePool<VulkanDescriptorSet, DescriptorSet> transient_descriptors;

    VulkanResources(RetireQueue& retire_queue)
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
        , transient_descriptors(VulkanDescriptorManager::MAX_DESCRIPTOR_SETS)
    {
    }

    ~VulkanResources()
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

    VulkanFence& get(FenceHandle handle) { return fences.get(handle); }
    VulkanGpuHeap& get(GpuHeapHandle handle) { return gpu_heaps.get(handle); }
    VulkanBufferResource& get(BufferHandle handle) { return buffers.get(handle); }
    VulkanImageResource& get(ImageHandle handle) { return images.get(handle); }
    VulkanSamplerState& get(SamplerHandle handle) { return samplers.get(handle); }
    VulkanShader& get(ShaderHandle handle) { return shaders.get(handle); }
    VulkanAccelerationStructure& get(AccelerationStructureHandle handle) { return acceleration_structures.get(handle); }
    VulkanPipeline& get(PipelineHandle handle) { return pipelines.get(handle); }
    VulkanSwapchain& get(SwapchainHandle handle) { return swapchains.get(handle); }
    VulkanCommandBuffer& get(CommandBufferHandle handle) { return command_buffers.get(handle); }
    VulkanDescriptorSet& get(DescriptorSetHandle handle)
    {
        return static_cast<VulkanDescriptorSet&>(*handle.operator->());
    }

  private:
    template <typename PoolT>
    static void check_leaks(const PoolT& pool, std::string_view name)
    {
        const uint32_t live_count = pool.get_live_count();
        MIZU_ASSERT(live_count == 0, "{} {} were not destroyed before destroying the device", live_count, name);
    }
};

} // namespace Mizu::Vulkan
