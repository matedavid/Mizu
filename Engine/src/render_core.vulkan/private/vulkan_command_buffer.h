#pragma once

#include <stack>

#include "render_core/rhi/command_buffer.h"
#include "render_core/rhi/render_pass.h"

#include "vulkan_core.h"
#include "vulkan_profiling.h"

namespace Mizu::Vulkan
{

struct VulkanCommandBufferAllocation
{
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
};

class VulkanCommandBuffer : public CommandBuffer
{
  public:
    VulkanCommandBuffer(CommandBufferType type);
    ~VulkanCommandBuffer() override;

    CommandBufferType get_type() const override { return m_type; }

    void begin() override;
    void end() override;

    void bind_descriptor_set(DescriptorSetHandle descriptor_set, uint32_t set) override;
    void push_constant(uint32_t size, const void* data) const override;

    void begin_render_pass(const RenderPassInfo& info) override;
    void end_render_pass() override;
    bool is_render_pass_active() const override { return m_render_pass_active; }

    void set_viewport(const Viewport& viewport) override;
    void set_scissor(const Scissor& scissor) override;

    void bind_pipeline(PipelineHandle pipeline) override;

    void bind_vertex_buffer(const BufferResource& vertex_buffer, uint64_t offset = 0) override;
    void bind_index_buffer(const BufferResource& index_buffer, IndexBufferFormat format, uint64_t offset = 0) override;

    void draw(uint32_t vertex_count, uint32_t first_vertex, uint32_t instance_count = 1, uint32_t first_instance = 0)
        override;
    void draw_indexed(
        uint32_t index_count,
        uint32_t first_index,
        uint32_t first_vertex,
        uint32_t instance_count = 1,
        uint32_t first_instance = 0) override;

    void draw_indirect(const BufferResource& buffer, uint64_t offset, uint32_t draw_count, uint32_t stride)
        const override;
    void draw_indirect_count(
        const BufferResource& buffer,
        uint64_t offset,
        const BufferResource& count_buffer,
        uint64_t count_buffer_offset,
        uint32_t max_draw_count,
        uint32_t stride) const override;

    void draw_indexed_indirect(const BufferResource& buffer, uint64_t offset, uint32_t draw_count, uint32_t stride)
        const override;
    void draw_indexed_indirect_count(
        const BufferResource& buffer,
        uint64_t offset,
        const BufferResource& count_buffer,
        uint64_t count_buffer_offset,
        uint32_t max_draw_count,
        uint32_t stride) const override;

    void dispatch(glm::uvec3 group_count) const override;

    void trace_rays(glm::uvec3 dimensions) const override;

    void transition_resource(const BufferTransitionInfo& info) const override;
    void transition_resource(const ImageTransitionInfo& info) const override;
    void transition_resource(const AccelerationStructureTransitionInfo& info) const override;
    void transition_resources(std::span<ResourceTransitionInfoT> infos) const override;

    void copy_buffer_to_buffer(
        const BufferResource& source,
        const BufferResource& dest,
        const CopyBufferToBufferInfo& info) const override;
    void copy_image_to_image(const ImageResource& source, const ImageResource& dest, const CopyImageToImageInfo& info)
        const override;
    void copy_buffer_to_image(
        const BufferResource& buffer,
        const ImageResource& image,
        const CopyBufferToImageInfo& info) const override;
    void copy_image_to_buffer(
        const ImageResource& image,
        const BufferResource& buffer,
        const CopyImageToBufferInfo& info) const override;

    void build_blas(AccelerationStructureHandle blas, const BufferResource& scratch_buffer) const override;
    void build_tlas(
        AccelerationStructureHandle tlas,
        std::span<AccelerationStructureInstanceData> instances,
        const BufferResourceView& instances_view,
        const BufferResourceView& scratch_view) const override;
    void update_tlas(
        AccelerationStructureHandle tlas,
        std::span<AccelerationStructureInstanceData> instances,
        const BufferResourceView& instances_view,
        const BufferResourceView& scratch_view) const override;

    void fill_buffer(const BufferResource& buffer, uint64_t size, uint64_t offset, uint32_t data) const override;

    void begin_gpu_marker(std::string_view label) override;
    void end_gpu_marker() override;

    VkCommandBuffer handle() const { return m_command_buffer; }

#if MIZU_PROFILING_ENABLED
    uint32_t get_profiling_frame_idx() const { return m_profiling_frame_idx; }
#endif

  private:
    VulkanCommandBufferAllocation m_allocation{};
    VkCommandBuffer m_command_buffer{VK_NULL_HANDLE};
    CommandBufferType m_type;

    bool m_render_pass_active = false;

    PipelineHandle m_bound_pipeline{};

#if MIZU_PROFILING_ENABLED
    TracyVkCtx m_tracy_ctx = nullptr;
    uint32_t m_profiling_frame_idx = 0;
    std::stack<tracy::VkCtxScope> m_profiling_zones{};
#endif

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    struct DebugBoundVertexBuffer
    {
        bool is_bound = false;
        uint64_t offset = 0;
        uint64_t remaining_size = 0;
        uint32_t stride = 0;
        uint32_t vertex_count = 0;
    };

    struct DebugBoundIndexBuffer
    {
        bool is_bound = false;
        IndexBufferFormat format = IndexBufferFormat::UInt32;
        uint64_t offset = 0;
        uint64_t remaining_size = 0;
        uint32_t index_size = 0;
        uint32_t index_count = 0;
    };

    DebugBoundVertexBuffer m_debug_bound_vertex_buffer{};
    DebugBoundIndexBuffer m_debug_bound_index_buffer{};
#endif
};

} // namespace Mizu::Vulkan
