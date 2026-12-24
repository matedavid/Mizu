#include "vulkan_command_buffer.h"

#include <array>
#include <cstddef>
#include <cstring>

#include "base/debug/assert.h"
#include "base/debug/logging.h"

#include "vulkan_acceleration_structure.h"
#include "vulkan_buffer_resource.h"
#include "vulkan_context.h"
#include "vulkan_core.h"
#include "vulkan_descriptors.h"
#include "vulkan_image_resource.h"
#include "vulkan_pipeline.h"
#include "vulkan_queue.h"
#include "vulkan_resource_view.h"
#include "vulkan_shader.h"
#include "vulkan_types.h"

namespace Mizu::Vulkan
{

static constexpr uint64_t DRAW_INDIRECT_ARGS_OFFSET = offsetof(DrawIndirectCommand, vertex_count);

static_assert(
    sizeof(DrawIndirectCommand) == sizeof(VkDrawIndirectCommand) + DRAW_INDIRECT_ARGS_OFFSET,
    "DrawIndirectCommand must be a VkDrawIndirectCommand prefixed by draw_index");

static constexpr uint64_t DRAW_INDEXED_INDIRECT_ARGS_OFFSET = offsetof(DrawIndexedIndirectCommand, index_count);

static_assert(
    sizeof(DrawIndexedIndirectCommand) == sizeof(VkDrawIndexedIndirectCommand) + DRAW_INDEXED_INDIRECT_ARGS_OFFSET,
    "DrawIndexedIndirectCommand must be a VkDrawIndexedIndirectCommand prefixed by draw_index");

VulkanCommandBuffer::VulkanCommandBuffer(CommandBufferType type) : m_type(type)
{
    m_command_buffer = VulkanContext.device->allocate_command_buffer(m_type);
    MIZU_ASSERT(m_command_buffer != VK_NULL_HANDLE, "Error allocating command buffers");
}

VulkanCommandBuffer::~VulkanCommandBuffer()
{
    VulkanContext.device->free_command_buffer(m_command_buffer, m_type);
}

void VulkanCommandBuffer::begin()
{
    VK_CHECK(vkResetCommandBuffer(m_command_buffer, 0));

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    m_debug_bound_vertex_buffer = {};
    m_debug_bound_index_buffer = {};
#endif

    VkCommandBufferBeginInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    VK_CHECK(vkBeginCommandBuffer(m_command_buffer, &info));

#if MIZU_PROFILING_ENABLED
    m_profiling_frame_idx = VulkanContext.current_frame_in_flight_idx;
    m_tracy_ctx = VulkanContext.device->get_native_queue(m_type).get_tracy_context(m_profiling_frame_idx);
#endif
}

void VulkanCommandBuffer::end()
{
    m_bound_pipeline = {};

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    m_debug_bound_vertex_buffer = {};
    m_debug_bound_index_buffer = {};
#endif

#if MIZU_PROFILING_ENABLED
    MIZU_ASSERT(m_profiling_zones.empty(), "Command buffer ended with {} open gpu markers", m_profiling_zones.size());
#endif

    VK_CHECK(vkEndCommandBuffer(m_command_buffer));
}

void VulkanCommandBuffer::bind_descriptor_set(DescriptorSetHandle descriptor_set, uint32_t set)
{
    MIZU_ASSERT(m_bound_pipeline.is_valid(), "Can't bind resource group because no pipeline has been bound");

    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    const VulkanDescriptorSet& native_descriptor_set = VulkanContext.device->get_resources().get(descriptor_set);

    VkDescriptorSet native_set = native_descriptor_set.handle();
    vkCmdBindDescriptorSets(
        m_command_buffer,
        VulkanPipeline::get_vulkan_pipeline_bind_point(native_pipeline.get_pipeline_type()),
        native_pipeline.get_pipeline_layout(),
        set,
        1,
        &native_set,
        0,
        nullptr);
}

void VulkanCommandBuffer::push_constant(uint32_t size, const void* data) const
{
    MIZU_ASSERT(m_bound_pipeline.is_valid(), "Can't push constant when no pipeline has been bound");

    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    const std::optional<PushConstantItem> constant_info_opt = native_pipeline.get_push_constant_info();
    MIZU_ASSERT(constant_info_opt.has_value(), "Bound pipeline does not have a push constant");

    const PushConstantItem& constant_info = *constant_info_opt;
    // MIZU_ASSERT(
    //     constant_info.size == size,
    //     "Size of push constant does not match expected (size = {}, expected = {})",
    //     size,
    //     constant_info.size);

    const VkShaderStageFlags vk_stage_flags = VulkanShader::get_vulkan_shader_stage_bits(constant_info.stage);
    vkCmdPushConstants(m_command_buffer, native_pipeline.get_pipeline_layout(), vk_stage_flags, 0, size, data);
}

void VulkanCommandBuffer::begin_render_pass(const RenderPassInfo& info)
{
    MIZU_ASSERT(!m_render_pass_active, "Can't bind RenderPass because a RenderPass is already active");
    MIZU_ASSERT(m_type == CommandBufferType::Graphics, "Can't begin render pass non Graphics Command Buffer");

    const glm::uvec2 extent = get_render_pass_extent(info);

    inplace_vector<VkRenderingAttachmentInfo, MAX_FRAMEBUFFER_COLOR_ATTACHMENTS> color_attachments;
    VkRenderingAttachmentInfo depth_stencil_attachment;

    for (const FramebufferAttachment& attachment : info.color_attachments)
    {
        const ImageResourceView& rtv = attachment.rtv;
        MIZU_ASSERT(rtv.image != nullptr, "Invalid image in rtv");

        VulkanImageResource& native_rtv_image = static_cast<VulkanImageResource&>(*rtv.image);

        const VulkanImageResourceView internal_rtv = native_rtv_image.as_rtv(rtv.desc);
        MIZU_ASSERT(!is_depth_format(internal_rtv.format), "Can't use a rtv with a depth format as a color attachment");

        VkRenderingAttachmentInfo& attachment_info = color_attachments.emplace_back();
        attachment_info.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment_info.pNext = nullptr;
        attachment_info.imageView = internal_rtv.handle;
        attachment_info.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment_info.loadOp = get_vulkan_load_operation(attachment.load_operation);
        attachment_info.storeOp = get_vulkan_store_operation(attachment.store_operation);
        attachment_info.clearValue = VkClearValue{
            .color = {{
                attachment.clear_value.r,
                attachment.clear_value.g,
                attachment.clear_value.b,
                attachment.clear_value.a,
            }},
        };
    }

    if (info.depth_stencil_attachment.has_value())
    {
        const FramebufferAttachment& attachment = *info.depth_stencil_attachment;

        const ImageResourceView& rtv = attachment.rtv;
        MIZU_ASSERT(rtv.image != nullptr, "Invalid image in rtv");

        VulkanImageResource& native_rtv_image = static_cast<VulkanImageResource&>(*rtv.image);

        const VulkanImageResourceView internal_rtv = native_rtv_image.as_rtv(rtv.desc);
        MIZU_ASSERT(
            is_depth_format(internal_rtv.format), "Can't use a rtv with a non depth format as a depth attachment");

        depth_stencil_attachment = VkRenderingAttachmentInfo{};
        depth_stencil_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth_stencil_attachment.pNext = nullptr;
        depth_stencil_attachment.imageView = internal_rtv.handle;
        depth_stencil_attachment.imageLayout = attachment.read_only ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                                    : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth_stencil_attachment.loadOp = get_vulkan_load_operation(attachment.load_operation);
        depth_stencil_attachment.storeOp = get_vulkan_store_operation(attachment.store_operation);
        depth_stencil_attachment.clearValue = VkClearValue{
            .depthStencil = {.depth = attachment.clear_value.r, .stencil = 0},
        };
    }

    VkRenderingInfo rendering_info{};
    rendering_info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering_info.pNext = nullptr;
    rendering_info.flags = 0;
    rendering_info.renderArea = VkRect2D{
        .offset = VkOffset2D{.x = 0, .y = 0},
        .extent = VkExtent2D{.width = extent.x, .height = extent.y},
    };
    rendering_info.layerCount = 1;
    rendering_info.viewMask = 0;
    rendering_info.colorAttachmentCount = static_cast<uint32_t>(color_attachments.size());
    rendering_info.pColorAttachments = color_attachments.data();
    rendering_info.pDepthAttachment = info.depth_stencil_attachment.has_value() ? &depth_stencil_attachment : nullptr;
    rendering_info.pStencilAttachment = nullptr;

    vkCmdBeginRendering(m_command_buffer, &rendering_info);

    set_viewport(Viewport{.width = static_cast<float>(extent.x), .height = static_cast<float>(extent.y)});
    set_scissor(Scissor{.width = extent.x, .height = extent.y});

    m_render_pass_active = true;
}

void VulkanCommandBuffer::end_render_pass()
{
    MIZU_ASSERT(m_render_pass_active, "Can't end RenderPass because no RenderPass is active");

    vkCmdEndRendering(m_command_buffer);

    m_render_pass_active = false;
}

void VulkanCommandBuffer::set_viewport(const Viewport& viewport)
{
    // Standard of the engine is NDC Y up, but vulkan rasterizes NDC Y down.
    // Negate the viewport to standarize, as negative viewport height is core since Vulkan 1.1.

    VkViewport vk_viewport{};
    vk_viewport.x = viewport.x;
    vk_viewport.y = viewport.y + viewport.height;
    vk_viewport.width = viewport.width;
    vk_viewport.height = -viewport.height;
    vk_viewport.minDepth = viewport.min_depth;
    vk_viewport.maxDepth = viewport.max_depth;

    vkCmdSetViewport(m_command_buffer, 0, 1, &vk_viewport);
}

void VulkanCommandBuffer::set_scissor(const Scissor& scissor)
{
    VkRect2D vk_scissor{};
    vk_scissor.offset = VkOffset2D{.x = scissor.x, .y = scissor.y};
    vk_scissor.extent = VkExtent2D{.width = scissor.width, .height = scissor.height};

    vkCmdSetScissor(m_command_buffer, 0, 1, &vk_scissor);
}

void VulkanCommandBuffer::bind_pipeline(PipelineHandle pipeline)
{
#if MIZU_VULKAN_VALIDATIONS_ENABLED
    if (m_render_pass_active)
    {
        MIZU_ASSERT(
            pipeline->get_pipeline_type() == PipelineType::Graphics,
            "Can't bind non graphics pipeline if a render pass is active");
    }
    else
    {
        MIZU_ASSERT(
            pipeline->get_pipeline_type() != PipelineType::Graphics,
            "Can't bind graphics pipeline because no render pass is active");
    }
#endif

    m_bound_pipeline = pipeline;

    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    const VkPipeline handle = native_pipeline.handle();
    const VkPipelineBindPoint bind_point =
        VulkanPipeline::get_vulkan_pipeline_bind_point(native_pipeline.get_pipeline_type());

    vkCmdBindPipeline(m_command_buffer, bind_point, handle);
}

void VulkanCommandBuffer::bind_vertex_buffer(const BufferResource& vertex_buffer, uint64_t offset)
{
    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(vertex_buffer);
    MIZU_ASSERT(
        native_buffer.get_usage() & BufferUsageBits::VertexBuffer,
        "Can't bind a vertex buffer that doesn't have the VertexBuffer usage flag");
    MIZU_ASSERT(offset <= native_buffer.get_size(), "Vertex buffer offset and size exceed buffer bounds");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const uint64_t remaining_size = native_buffer.get_size() - offset;
    MIZU_ASSERT(native_buffer.get_stride() > 0, "Can't bind a vertex buffer with stride 0");
    MIZU_ASSERT(
        remaining_size % native_buffer.get_stride() == 0,
        "Vertex buffer remaining size {} is not aligned to stride {}",
        remaining_size,
        native_buffer.get_stride());

    m_debug_bound_vertex_buffer = {
        .is_bound = true,
        .offset = offset,
        .remaining_size = remaining_size,
        .stride = native_buffer.get_stride(),
        .vertex_count = static_cast<uint32_t>(remaining_size / native_buffer.get_stride()),
    };
#endif

    const std::array<VkBuffer, 1> vertex_buffers = {native_buffer.handle()};
    const VkDeviceSize offsets[] = {offset};

    vkCmdBindVertexBuffers(
        m_command_buffer, 0, static_cast<uint32_t>(vertex_buffers.size()), vertex_buffers.data(), offsets);
}

void VulkanCommandBuffer::bind_index_buffer(
    const BufferResource& index_buffer,
    IndexBufferFormat format,
    uint64_t offset)
{
    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(index_buffer);
    MIZU_ASSERT(
        native_buffer.get_usage() & BufferUsageBits::IndexBuffer,
        "Can't bind an index buffer that doesn't have the IndexBuffer usage flag");

    [[maybe_unused]] const auto get_index_size = [](IndexBufferFormat format) {
        switch (format)
        {
        case IndexBufferFormat::UInt16:
            return sizeof(uint16_t);
        case IndexBufferFormat::UInt32:
            return sizeof(uint32_t);
        }
    };

    MIZU_ASSERT(offset <= native_buffer.get_size(), "Index buffer offset and size exceed buffer bounds");
    MIZU_ASSERT(
        offset % get_index_size(format) == 0,
        "Index buffer offset {} is not aligned to index size {}",
        offset,
        get_index_size(format));

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const uint64_t remaining_size = native_buffer.get_size() - offset;
    const uint32_t index_size = static_cast<uint32_t>(get_index_size(format));
    MIZU_ASSERT(
        remaining_size % index_size == 0,
        "Index buffer remaining size {} is not aligned to index size {}",
        remaining_size,
        index_size);

    m_debug_bound_index_buffer = {
        .is_bound = true,
        .format = format,
        .offset = offset,
        .remaining_size = remaining_size,
        .index_size = index_size,
        .index_count = static_cast<uint32_t>(remaining_size / index_size),
    };
#endif

    const VkIndexType vk_index_type = get_vulkan_index_type(format);
    vkCmdBindIndexBuffer(m_command_buffer, native_buffer.handle(), offset, vk_index_type);
}

void VulkanCommandBuffer::draw(
    uint32_t vertex_count,
    uint32_t first_vertex,
    uint32_t instance_count,
    uint32_t first_instance)
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw because no vertex buffer has been bound");

        MIZU_ASSERT(
            first_vertex <= m_debug_bound_vertex_buffer.vertex_count,
            "Requested first_vertex {} exceeds bound vertex count {}",
            first_vertex,
            m_debug_bound_vertex_buffer.vertex_count);
        MIZU_ASSERT(
            vertex_count <= m_debug_bound_vertex_buffer.vertex_count - first_vertex,
            "Requested vertex_count {} at first_vertex {} exceeds bound vertex count {}",
            vertex_count,
            first_vertex,
            m_debug_bound_vertex_buffer.vertex_count);
    }
#endif

    vkCmdDraw(m_command_buffer, vertex_count, instance_count, first_vertex, first_instance);
}

void VulkanCommandBuffer::draw_indexed(
    uint32_t index_count,
    uint32_t first_index,
    uint32_t first_vertex,
    uint32_t instance_count,
    uint32_t first_instance)
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indexed because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indexed because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    MIZU_ASSERT(m_debug_bound_index_buffer.is_bound, "Can't draw_indexed because no index buffer has been bound");

    MIZU_ASSERT(
        first_index <= m_debug_bound_index_buffer.index_count,
        "Requested first_index {} exceeds bound index count {}",
        first_index,
        m_debug_bound_index_buffer.index_count);
    MIZU_ASSERT(
        index_count <= m_debug_bound_index_buffer.index_count - first_index,
        "Requested index_count {} at first_index {} exceeds bound index count {}",
        index_count,
        first_index,
        m_debug_bound_index_buffer.index_count);

    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw_indexed because no vertex buffer has been bound");
        MIZU_ASSERT(
            first_vertex <= m_debug_bound_vertex_buffer.vertex_count,
            "Requested first_vertex {} exceeds bound vertex count {}",
            first_vertex,
            m_debug_bound_vertex_buffer.vertex_count);
    }
#endif

    vkCmdDrawIndexed(
        m_command_buffer, index_count, instance_count, first_index, static_cast<int32_t>(first_vertex), first_instance);
}

void VulkanCommandBuffer::draw_indirect(
    const BufferResource& buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indirect because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indirect because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(
            m_debug_bound_vertex_buffer.is_bound, "Can't draw_indirect because no vertex buffer has been bound");
    }

    MIZU_ASSERT(
        (stride % 4 == 0) && stride >= sizeof(DrawIndirectCommand),
        "stride must be a multiple of 4 and must be greater than or equal to sizeof(DrawIndirectCommand)");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
#endif

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);

    // `offset` points at a DrawIndirectCommand, skip the leading draw_index to reach the native arguments
    vkCmdDrawIndirect(m_command_buffer, native_buffer.handle(), offset + DRAW_INDIRECT_ARGS_OFFSET, draw_count, stride);
}

void VulkanCommandBuffer::draw_indirect_count(
    const BufferResource& buffer,
    uint64_t offset,
    const BufferResource& count_buffer,
    uint64_t count_buffer_offset,
    uint32_t max_draw_count,
    uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indirect_count because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indirect_count because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(
            m_debug_bound_vertex_buffer.is_bound, "Can't draw_indirect_count because no vertex buffer has been bound");
    }

    MIZU_ASSERT(
        (stride % 4 == 0) && stride >= sizeof(DrawIndirectCommand),
        "stride must be a multiple of 4 and must be greater than or equal to sizeof(DrawIndirectCommand)");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
    MIZU_ASSERT(count_buffer_offset % 4 == 0, "count_buffer_offset must be a multiple of 4");
#endif

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);
    const VulkanBufferResource& native_count_buffer = static_cast<const VulkanBufferResource&>(count_buffer);

    // `offset` points at a DrawIndirectCommand, skip the leading draw_index to reach the native arguments
    vkCmdDrawIndirectCount(
        m_command_buffer,
        native_buffer.handle(),
        offset + DRAW_INDIRECT_ARGS_OFFSET,
        native_count_buffer.handle(),
        count_buffer_offset,
        max_draw_count,
        stride);
}

void VulkanCommandBuffer::draw_indexed_indirect(
    const BufferResource& buffer,
    uint64_t offset,
    uint32_t draw_count,
    uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indexed_indirect because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indexed_indirect because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw_indexed because no vertex buffer has been bound");
    }
    MIZU_ASSERT(m_debug_bound_index_buffer.is_bound, "Can't draw_indexed because no index buffer has been bound");

    MIZU_ASSERT(
        (stride % 4 == 0) && stride >= sizeof(DrawIndexedIndirectCommand),
        "stride must be a multiple of 4 and must be greater than or equal to sizeof(DrawIndexedIndirectCommand)");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
#endif

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);

    // `offset` points at a DrawIndexedIndirectCommand, skip the leading draw_index to reach the native arguments
    vkCmdDrawIndexedIndirect(
        m_command_buffer, native_buffer.handle(), offset + DRAW_INDEXED_INDIRECT_ARGS_OFFSET, draw_count, stride);
}

void VulkanCommandBuffer::draw_indexed_indirect_count(
    const BufferResource& buffer,
    uint64_t offset,
    const BufferResource& count_buffer,
    uint64_t count_buffer_offset,
    uint32_t max_draw_count,
    uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indexed_indirect_count because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indexed_indirect_count because no graphics pipeline has been bound");

#if MIZU_VULKAN_VALIDATIONS_ENABLED
    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw_indexed because no vertex buffer has been bound");
    }
    MIZU_ASSERT(m_debug_bound_index_buffer.is_bound, "Can't draw_indexed because no index buffer has been bound");

    MIZU_ASSERT(
        (stride % 4 == 0) && stride >= sizeof(DrawIndexedIndirectCommand),
        "stride must be a multiple of 4 and must be greater than or equal to sizeof(DrawIndexedIndirectCommand)");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
    MIZU_ASSERT(count_buffer_offset % 4 == 0, "count_buffer_offset must be a multiple of 4");
#endif

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);
    const VulkanBufferResource& native_count_buffer = static_cast<const VulkanBufferResource&>(count_buffer);

    // `offset` points at a DrawIndexedIndirectCommand, skip the leading draw_index to reach the native arguments
    vkCmdDrawIndexedIndirectCount(
        m_command_buffer,
        native_buffer.handle(),
        offset + DRAW_INDEXED_INDIRECT_ARGS_OFFSET,
        native_count_buffer.handle(),
        count_buffer_offset,
        max_draw_count,
        stride);
}

void VulkanCommandBuffer::dispatch(glm::uvec3 group_count) const
{
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Compute,
        "Can't draw_indexed_instance because no compute pipeline has been bound");

    vkCmdDispatch(m_command_buffer, group_count.x, group_count.y, group_count.z);
}

void VulkanCommandBuffer::trace_rays(glm::uvec3 dimensions) const
{
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::RayTracing,
        "Can't draw_indexed_instance because no ray tracing pipeline has been bound");

    const VulkanPipeline& native_pipeline = VulkanContext.device->get_resources().get(m_bound_pipeline);
    const VkStridedDeviceAddressRegionKHR& raygen_region = native_pipeline.get_ray_generation_region();
    const VkStridedDeviceAddressRegionKHR& miss_region = native_pipeline.get_miss_region();
    const VkStridedDeviceAddressRegionKHR& hit_region = native_pipeline.get_hit_region();
    const VkStridedDeviceAddressRegionKHR& call_region = native_pipeline.get_call_region();

    vkCmdTraceRaysKHR(
        m_command_buffer,
        &raygen_region,
        &miss_region,
        &hit_region,
        &call_region,
        dimensions.x,
        dimensions.y,
        dimensions.z);
}

static uint32_t get_vulkan_transition_queue_family_index(const std::optional<CommandBufferType>& type)
{
    if (!type.has_value())
        return VK_QUEUE_FAMILY_IGNORED;

    return VulkanContext.device->get_native_queue(*type).family();
}

static std::optional<VkBufferMemoryBarrier2> get_vulkan_memory_barrier(
    const BufferTransitionInfo& info,
    CommandBufferType type)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    // In vulkan buffers have no layout, so a state change never requires a layout transition. It does still require a
    // memory dependency, so that writes performed in the old state are visible to the accesses in the new state.
    // Release and acquire modes additionally carry the queue family ownership transfer.

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(info.buffer);

    const uint32_t src_queue_family = get_vulkan_transition_queue_family_index(info.src_queue_family);
    const uint32_t dst_queue_family = get_vulkan_transition_queue_family_index(info.dst_queue_family);

    if ((src_queue_family != VK_QUEUE_FAMILY_IGNORED || dst_queue_family != VK_QUEUE_FAMILY_IGNORED)
        && native_buffer.get_sharing_mode() == ResourceSharingMode::Concurrent)
    {
        MIZU_LOG_WARNING(
            "Specifying source of destination queue family when resource has ResourceSharingMode::Concurrent");
    }

    const auto get_vulkan_access_mask = [](BufferResourceState state) -> VkAccessFlags2 {
        switch (state)
        {
        case BufferResourceState::Undefined:
            return 0;
        case BufferResourceState::ShaderReadOnly:
            return VK_ACCESS_SHADER_READ_BIT;
        case BufferResourceState::UnorderedAccess:
            return VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        case BufferResourceState::TransferSrc:
            return VK_ACCESS_TRANSFER_READ_BIT;
        case BufferResourceState::TransferDst:
            return VK_ACCESS_TRANSFER_WRITE_BIT;
        case BufferResourceState::AccelStructScratch:
            return VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        case BufferResourceState::AccelStructBuildInput:
            return VK_ACCESS_SHADER_READ_BIT;
        case BufferResourceState::IndirectArgument:
            return VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        };
    };

    const auto get_vulkan_pipeline_stage_flags = [&](BufferResourceState state) -> VkPipelineStageFlags2 {
        switch (state)
        {
        case BufferResourceState::Undefined:
            return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        case BufferResourceState::ShaderReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                       | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            }
            else
            {
                return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            }
        case BufferResourceState::UnorderedAccess:
            return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        case BufferResourceState::TransferSrc:
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case BufferResourceState::TransferDst:
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case BufferResourceState::AccelStructScratch:
        case BufferResourceState::AccelStructBuildInput:
            return VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        case BufferResourceState::IndirectArgument:
            return VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
        }
    };

    VkAccessFlags2 src_access_mask = get_vulkan_access_mask(info.old_state);
    VkAccessFlags2 dst_access_mask = get_vulkan_access_mask(info.new_state);

    VkPipelineStageFlags2 src_stage_mask = get_vulkan_pipeline_stage_flags(info.old_state);
    VkPipelineStageFlags2 dst_stage_mask = get_vulkan_pipeline_stage_flags(info.new_state);

    if (info.transition_mode == ResourceTransitionMode::Release)
    {
        dst_access_mask = 0;
        dst_stage_mask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    }
    else if (info.transition_mode == ResourceTransitionMode::Acquire)
    {
        src_access_mask = 0;
        src_stage_mask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    }

    VkBufferMemoryBarrier2 memory_barrier{};
    memory_barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
    memory_barrier.srcStageMask = src_stage_mask;
    memory_barrier.srcAccessMask = src_access_mask;
    memory_barrier.dstStageMask = dst_stage_mask;
    memory_barrier.dstAccessMask = dst_access_mask;
    memory_barrier.srcQueueFamilyIndex = src_queue_family;
    memory_barrier.dstQueueFamilyIndex = dst_queue_family;
    memory_barrier.buffer = native_buffer.handle();
    memory_barrier.offset = info.offset;
    memory_barrier.size = info.size;

    return memory_barrier;
}

static std::optional<VkImageMemoryBarrier2> get_vulkan_memory_barrier(
    const ImageTransitionInfo& info,
    CommandBufferType type)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    const VulkanImageResource& native_image = static_cast<const VulkanImageResource&>(info.image);

    const VkImageLayout old_layout = get_vulkan_image_resource_state(info.old_state);
    const VkImageLayout new_layout = get_vulkan_image_resource_state(info.new_state);

    const uint32_t src_queue_family = get_vulkan_transition_queue_family_index(info.src_queue_family);
    const uint32_t dst_queue_family = get_vulkan_transition_queue_family_index(info.dst_queue_family);

    if ((src_queue_family != VK_QUEUE_FAMILY_IGNORED || dst_queue_family != VK_QUEUE_FAMILY_IGNORED)
        && native_image.get_sharing_mode() == ResourceSharingMode::Concurrent)
    {
        MIZU_LOG_WARNING(
            "Specifying source of destination queue family when resource has ResourceSharingMode::Concurrent");
    }

    const auto get_vulkan_access_mask = [&](ImageResourceState state) -> VkAccessFlags2 {
        switch (state)
        {
        case ImageResourceState::Undefined:
            return 0;
        case ImageResourceState::ShaderReadOnly:
            return VK_ACCESS_SHADER_READ_BIT;
        case ImageResourceState::UnorderedAccess:
            return VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        case ImageResourceState::TransferSrc:
            return VK_ACCESS_TRANSFER_READ_BIT;
        case ImageResourceState::TransferDst:
            return VK_ACCESS_TRANSFER_WRITE_BIT;
        case ImageResourceState::ColorAttachment:
            return VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        case ImageResourceState::DepthStencilAttachment:
            return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        case ImageResourceState::DepthStencilReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
            }
            return VK_ACCESS_SHADER_READ_BIT;
        case ImageResourceState::Present:
            return VK_ACCESS_MEMORY_READ_BIT;
        }
    };

    const auto get_vulkan_pipeline_stage_flags = [&](ImageResourceState state) -> VkPipelineStageFlags2 {
        switch (state)
        {
        case ImageResourceState::Undefined:
            return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        case ImageResourceState::ShaderReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                       | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            }
            else
            {
                return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            }
        case ImageResourceState::UnorderedAccess:
            return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        case ImageResourceState::TransferSrc:
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case ImageResourceState::TransferDst:
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case ImageResourceState::ColorAttachment:
            return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        case ImageResourceState::DepthStencilAttachment:
            return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        case ImageResourceState::DepthStencilReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT
                       | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                       | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            }
            return VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        case ImageResourceState::Present:
            return VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        }
    };

    VkAccessFlags2 src_access_mask = get_vulkan_access_mask(info.old_state);
    VkAccessFlags2 dst_access_mask = get_vulkan_access_mask(info.new_state);

    VkPipelineStageFlags2 src_stage_mask = get_vulkan_pipeline_stage_flags(info.old_state);
    VkPipelineStageFlags2 dst_stage_mask = get_vulkan_pipeline_stage_flags(info.new_state);

    if (info.transition_mode == ResourceTransitionMode::Release)
    {
        dst_access_mask = 0;
        dst_stage_mask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    }
    else if (info.transition_mode == ResourceTransitionMode::Acquire)
    {
        src_access_mask = 0;
        src_stage_mask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    }

    VkImageSubresourceRange subresource_range{};
    subresource_range.aspectMask =
        is_depth_format(native_image.get_format()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    subresource_range.baseMipLevel = info.view_desc.mip_base;
    subresource_range.levelCount = info.view_desc.mip_count;
    subresource_range.baseArrayLayer = info.view_desc.layer_base;
    subresource_range.layerCount = info.view_desc.layer_count;

    VkImageMemoryBarrier2 memory_barrier{};
    memory_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    memory_barrier.srcStageMask = src_stage_mask;
    memory_barrier.srcAccessMask = src_access_mask;
    memory_barrier.dstStageMask = dst_stage_mask;
    memory_barrier.dstAccessMask = dst_access_mask;
    memory_barrier.oldLayout = old_layout;
    memory_barrier.newLayout = new_layout;
    memory_barrier.srcQueueFamilyIndex = src_queue_family;
    memory_barrier.dstQueueFamilyIndex = dst_queue_family;
    memory_barrier.image = native_image.handle();
    memory_barrier.subresourceRange = subresource_range;

    return memory_barrier;
}

static std::optional<VkBufferMemoryBarrier2> get_vulkan_memory_barrier(
    const AccelerationStructureTransitionInfo& info,
    CommandBufferType)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    const VulkanAccelerationStructure& native_as = VulkanContext.device->get_resources().get(info.accel_struct);

    const auto get_vulkan_access_mask = [](AccelerationStructureResourceState state) -> VkAccessFlags2 {
        switch (state)
        {
        case AccelerationStructureResourceState::Undefined:
            return 0;
        case AccelerationStructureResourceState::AccelStructRead:
            return VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        case AccelerationStructureResourceState::AccelStructWrite:
            return VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        default:
            MIZU_ASSERT(false, "Invalid acceleration structure resource state");
            return 0;
        }
    };

    const auto get_vulkan_pipeline_stage_flags = [](AccelerationStructureResourceState state) -> VkPipelineStageFlags2 {
        switch (state)
        {
        case AccelerationStructureResourceState::Undefined:
            return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        case AccelerationStructureResourceState::AccelStructRead:
            return VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
                   | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
        case AccelerationStructureResourceState::AccelStructWrite:
            return VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        default:
            MIZU_ASSERT(false, "Invalid acceleration structure resource state");
            return 0;
        }
    };

    const uint32_t src_queue_family = get_vulkan_transition_queue_family_index(info.src_queue_family);
    const uint32_t dst_queue_family = get_vulkan_transition_queue_family_index(info.dst_queue_family);

    VkAccessFlags2 src_access_mask = get_vulkan_access_mask(info.old_state);
    VkAccessFlags2 dst_access_mask = get_vulkan_access_mask(info.new_state);

    const VkPipelineStageFlags2 src_stage_mask = get_vulkan_pipeline_stage_flags(info.old_state);
    const VkPipelineStageFlags2 dst_stage_mask = get_vulkan_pipeline_stage_flags(info.new_state);

    if (info.transition_mode == ResourceTransitionMode::Release)
        dst_access_mask = 0;
    else if (info.transition_mode == ResourceTransitionMode::Acquire)
        src_access_mask = 0;

    VkBufferMemoryBarrier2 memory_barrier{};
    memory_barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
    memory_barrier.srcStageMask = src_stage_mask;
    memory_barrier.srcAccessMask = src_access_mask;
    memory_barrier.dstStageMask = dst_stage_mask;
    memory_barrier.dstAccessMask = dst_access_mask;
    memory_barrier.srcQueueFamilyIndex = src_queue_family;
    memory_barrier.dstQueueFamilyIndex = dst_queue_family;
    memory_barrier.buffer = native_as.get_as_buffer()->handle();
    memory_barrier.offset = 0;
    memory_barrier.size = VK_WHOLE_SIZE;

    return memory_barrier;
}

void VulkanCommandBuffer::transition_resource(const BufferTransitionInfo& info) const
{
    const std::optional<VkBufferMemoryBarrier2> buffer_memory_barrier = get_vulkan_memory_barrier(info, m_type);
    if (!buffer_memory_barrier.has_value())
        return;

    VkDependencyInfo dependency_info{};
    dependency_info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency_info.bufferMemoryBarrierCount = 1;
    dependency_info.pBufferMemoryBarriers = &buffer_memory_barrier.value();

    vkCmdPipelineBarrier2(m_command_buffer, &dependency_info);
}

void VulkanCommandBuffer::transition_resource(const ImageTransitionInfo& info) const
{
    const std::optional<VkImageMemoryBarrier2> image_memory_barrier = get_vulkan_memory_barrier(info, m_type);
    if (!image_memory_barrier.has_value())
        return;

    VkDependencyInfo dependency_info{};
    dependency_info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency_info.imageMemoryBarrierCount = 1;
    dependency_info.pImageMemoryBarriers = &image_memory_barrier.value();

    vkCmdPipelineBarrier2(m_command_buffer, &dependency_info);
}

void VulkanCommandBuffer::transition_resource(const AccelerationStructureTransitionInfo& info) const
{
    const std::optional<VkBufferMemoryBarrier2> as_memory_barrier = get_vulkan_memory_barrier(info, m_type);
    if (!as_memory_barrier.has_value())
        return;

    VkDependencyInfo dependency_info{};
    dependency_info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency_info.bufferMemoryBarrierCount = 1;
    dependency_info.pBufferMemoryBarriers = &as_memory_barrier.value();

    vkCmdPipelineBarrier2(m_command_buffer, &dependency_info);
}

void VulkanCommandBuffer::transition_resources(std::span<ResourceTransitionInfoT> infos) const
{
    constexpr size_t NUM_INPLACE_BARRIERS = 16;

    // TODO: Not good idea to be inplace_vectors, what if we have more? But this is to prevent dynamic allocation :)
    inplace_vector<VkBufferMemoryBarrier2, NUM_INPLACE_BARRIERS> buffer_barriers{};
    inplace_vector<VkImageMemoryBarrier2, NUM_INPLACE_BARRIERS> image_barriers{};

    struct AddMemoryBarrierOperator
    {
        decltype(buffer_barriers)& buffer_barriers;
        decltype(image_barriers)& image_barriers;

        void operator()(const VkBufferMemoryBarrier2& barrier) const { buffer_barriers.push_back(barrier); }
        void operator()(const VkImageMemoryBarrier2& barrier) const { image_barriers.push_back(barrier); }
    };

    AddMemoryBarrierOperator add_memory_barrier{buffer_barriers, image_barriers};

    for (const ResourceTransitionInfoT& info : infos)
    {
        std::visit(
            [&](const auto& value) {
                const auto barrier = get_vulkan_memory_barrier(value, m_type);

                if (barrier.has_value())
                {
                    add_memory_barrier(*barrier);
                }
            },
            info);
    }

    VkDependencyInfo dependency_info{};
    dependency_info.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency_info.bufferMemoryBarrierCount = static_cast<uint32_t>(buffer_barriers.size());
    dependency_info.pBufferMemoryBarriers = buffer_barriers.data();
    dependency_info.imageMemoryBarrierCount = static_cast<uint32_t>(image_barriers.size());
    dependency_info.pImageMemoryBarriers = image_barriers.data();

    vkCmdPipelineBarrier2(m_command_buffer, &dependency_info);
}

static VkImageSubresourceLayers get_vulkan_image_subresource_layers(
    const ImageSubresourceLayers layers,
    const VulkanImageResource& image)
{
    uint32_t mip_level = layers.mip_level;
    uint32_t base_array_layer = layers.base_array_layer;
    uint32_t layer_count = layers.layer_count;

    if (mip_level >= image.get_num_mips())
    {
        MIZU_LOG_ERROR("Requested mip level {} exceeds number of mips {} in image", mip_level, image.get_num_mips());

        mip_level = image.get_num_mips() - 1;
    }

    if (base_array_layer >= image.get_num_layers())
    {
        MIZU_LOG_ERROR(
            "Requested base array layer {} exceeds number of layers {} in image",
            base_array_layer,
            image.get_num_layers());

        base_array_layer = image.get_num_layers() - 1;
    }

    if (layer_count == 0 || (base_array_layer + layer_count > image.get_num_layers()))
    {
        MIZU_LOG_ERROR(
            "Requested layer count {} with base array layer {} exceeds number of layers {} in image",
            layer_count,
            base_array_layer,
            image.get_num_layers());

        layer_count = image.get_num_layers() - base_array_layer;
    }

    const VkImageAspectFlagBits aspect_mask =
        is_depth_format(image.get_format()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;

    return VkImageSubresourceLayers{
        .aspectMask = static_cast<VkImageAspectFlags>(aspect_mask),
        .mipLevel = mip_level,
        .baseArrayLayer = base_array_layer,
        .layerCount = layer_count,
    };
}

void VulkanCommandBuffer::copy_buffer_to_buffer(
    const BufferResource& source,
    const BufferResource& dest,
    const CopyBufferToBufferInfo& info) const
{
    MIZU_ASSERT(info.size > 0, "Size of data to copy must be greater than 0");
    MIZU_ASSERT(info.src_offset + info.size <= source.get_size(), "Source offset and size exceed buffer size");
    MIZU_ASSERT(info.dst_offset + info.size <= dest.get_size(), "Destination offset and size exceed buffer size");

    const VulkanBufferResource& native_source = static_cast<const VulkanBufferResource&>(source);
    const VulkanBufferResource& native_dest = static_cast<const VulkanBufferResource&>(dest);

    VkBufferCopy copy{};
    copy.srcOffset = info.src_offset;
    copy.dstOffset = info.dst_offset;
    copy.size = info.size;

    vkCmdCopyBuffer(m_command_buffer, native_source.handle(), native_dest.handle(), 1, &copy);
}

void VulkanCommandBuffer::copy_image_to_image(
    const ImageResource& source,
    const ImageResource& dest,
    const CopyImageToImageInfo& info) const
{
    const VulkanImageResource& native_source = static_cast<const VulkanImageResource&>(source);
    const VulkanImageResource& native_dest = static_cast<const VulkanImageResource&>(dest);

    const VkOffset3D src_offset{
        .x = static_cast<int32_t>(info.source_offset.x),
        .y = static_cast<int32_t>(info.source_offset.y),
        .z = static_cast<int32_t>(info.source_offset.z),
    };

    const VkOffset3D dst_offset{
        .x = static_cast<int32_t>(info.dest_offset.x),
        .y = static_cast<int32_t>(info.dest_offset.y),
        .z = static_cast<int32_t>(info.dest_offset.z),
    };

    const VkExtent3D extent{
        .width = info.extent.x,
        .height = info.extent.y,
        .depth = info.extent.z,
    };

    VkImageCopy region{};
    region.srcSubresource = get_vulkan_image_subresource_layers(info.source_subresource_layers, native_source);
    region.srcOffset = src_offset;
    region.dstSubresource = get_vulkan_image_subresource_layers(info.dest_subresource_layers, native_dest);
    region.dstOffset = dst_offset;
    region.extent = extent;

    vkCmdCopyImage(
        m_command_buffer,
        native_source.handle(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        native_dest.handle(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region);
}

void VulkanCommandBuffer::copy_buffer_to_image(
    const BufferResource& buffer,
    const ImageResource& image,
    const CopyBufferToImageInfo& info) const
{
    const VulkanImageResource& native_image = static_cast<const VulkanImageResource&>(image);
    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);

    MIZU_ASSERT(info.buffer_offset <= buffer.get_size(), "Buffer offset exceeds buffer size");

    const VkOffset3D image_offset{
        .x = static_cast<int32_t>(info.image_offset.x),
        .y = static_cast<int32_t>(info.image_offset.y),
        .z = static_cast<int32_t>(info.image_offset.z),
    };

    VkExtent3D image_extent{
        .width = info.image_extent.x,
        .height = info.image_extent.y,
        .depth = info.image_extent.z,
    };

    if (image_extent.width == 0 || image_extent.width > native_image.get_width())
    {
        MIZU_LOG_ERROR(
            "Requested image width {} is invalid, using image width {} instead",
            image_extent.width,
            native_image.get_width());

        image_extent.width = native_image.get_width();
    }

    if (image_extent.height == 0 || image_extent.height > native_image.get_height())
    {
        MIZU_LOG_ERROR(
            "Requested image height {} is invalid, using image height {} instead",
            image_extent.height,
            native_image.get_height());

        image_extent.height = native_image.get_height();
    }

    if (image_extent.depth == 0 || image_extent.depth > native_image.get_depth())
    {
        MIZU_LOG_ERROR(
            "Requested image depth {} is invalid, using image depth {} instead",
            image_extent.depth,
            native_image.get_depth());

        image_extent.depth = native_image.get_depth();
    }

    VkBufferImageCopy region{};
    region.bufferOffset = info.buffer_offset;
    region.bufferRowLength = info.buffer_row_length;
    region.bufferImageHeight = info.buffer_image_height;
    region.imageSubresource = get_vulkan_image_subresource_layers(info.image_subresource_layers, native_image);
    region.imageOffset = image_offset;
    region.imageExtent = image_extent;

    vkCmdCopyBufferToImage(
        m_command_buffer,
        native_buffer.handle(),
        native_image.handle(),
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region);
}

void VulkanCommandBuffer::copy_image_to_buffer(
    const ImageResource& image,
    const BufferResource& buffer,
    const CopyImageToBufferInfo& info) const
{
    const VulkanImageResource& native_image = static_cast<const VulkanImageResource&>(image);
    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);

    MIZU_ASSERT(info.buffer_offset <= buffer.get_size(), "Buffer offset exceeds buffer size");

    uint32_t mip_level = info.image_subresource_layers.mip_level;
    uint32_t base_array_layer = info.image_subresource_layers.base_array_layer;
    uint32_t layer_count = info.image_subresource_layers.layer_count;

    if (mip_level >= image.get_num_mips())
    {
        MIZU_LOG_ERROR("Requested mip level {} exceeds number of mips {} in image", mip_level, image.get_num_mips());
        mip_level = image.get_num_mips() - 1;
    }

    if (base_array_layer >= image.get_num_layers())
    {
        MIZU_LOG_ERROR(
            "Requested base array layer {} exceeds number of layers {} in image",
            base_array_layer,
            image.get_num_layers());
        base_array_layer = image.get_num_layers() - 1;
    }

    if (layer_count == 0 || (base_array_layer + layer_count > image.get_num_layers()))
    {
        MIZU_LOG_ERROR(
            "Requested layer count {} with base array layer {} exceeds number of layers {} in image",
            layer_count,
            base_array_layer,
            image.get_num_layers());
        layer_count = image.get_num_layers() - base_array_layer;
    }

    const VkOffset3D image_offset{
        .x = static_cast<int32_t>(info.image_offset.x),
        .y = static_cast<int32_t>(info.image_offset.y),
        .z = static_cast<int32_t>(info.image_offset.z),
    };

    VkExtent3D image_extent{
        .width = info.image_extent.x,
        .height = info.image_extent.y,
        .depth = info.image_extent.z,
    };

    if (image_extent.width == 0 || image_extent.width > native_image.get_width())
    {
        MIZU_LOG_ERROR(
            "Requested image width {} is invalid, using image width {} instead",
            image_extent.width,
            native_image.get_width());
        image_extent.width = native_image.get_width();
    }

    if (image_extent.height == 0 || image_extent.height > native_image.get_height())
    {
        MIZU_LOG_ERROR(
            "Requested image height {} is invalid, using image height {} instead",
            image_extent.height,
            native_image.get_height());
        image_extent.height = native_image.get_height();
    }

    if (image_extent.depth == 0 || image_extent.depth > native_image.get_depth())
    {
        MIZU_LOG_ERROR(
            "Requested image depth {} is invalid, using image depth {} instead",
            image_extent.depth,
            native_image.get_depth());
        image_extent.depth = native_image.get_depth();
    }

    VkBufferImageCopy region{};
    region.bufferOffset = info.buffer_offset;
    region.bufferRowLength = info.buffer_row_length;
    region.bufferImageHeight = info.buffer_image_height;
    region.imageSubresource.aspectMask =
        is_depth_format(native_image.get_format()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = mip_level;
    region.imageSubresource.baseArrayLayer = base_array_layer;
    region.imageSubresource.layerCount = layer_count;
    region.imageOffset = image_offset;
    region.imageExtent = image_extent;

    vkCmdCopyImageToBuffer(
        m_command_buffer,
        native_image.handle(),
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        native_buffer.handle(),
        1,
        &region);
}

void VulkanCommandBuffer::build_blas(AccelerationStructureHandle blas, const BufferResource& scratch_buffer) const
{
    MIZU_ASSERT(blas->get_type() == AccelerationStructureType::BottomLevel, "Acceleration structure is not BLAS");

    const VulkanAccelerationStructure& native_blas = VulkanContext.device->get_resources().get(blas);
    const VulkanBufferResource& native_scratch_buffer = static_cast<const VulkanBufferResource&>(scratch_buffer);

    const VkAccelerationStructureGeometryKHR geometry = native_blas.get_geometry();
    const VkAccelerationStructureBuildRangeInfoKHR& build_range_info = native_blas.get_build_range_info();

    VkAccelerationStructureBuildGeometryInfoKHR build_info{};
    build_info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    build_info.flags = native_blas.get_flags();
    build_info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    build_info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build_info.geometryCount = 1;
    build_info.pGeometries = &geometry;
    build_info.dstAccelerationStructure = native_blas.handle();
    build_info.scratchData.deviceAddress = get_device_address(native_scratch_buffer.handle());

    const VkAccelerationStructureBuildRangeInfoKHR* build_range = &build_range_info;
    vkCmdBuildAccelerationStructuresKHR(m_command_buffer, 1, &build_info, &build_range);
}

static void build_tlas_internal(
    VkCommandBuffer command,
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view,
    VkBuildAccelerationStructureModeKHR build_mode)
{
    MIZU_ASSERT(tlas->get_type() == AccelerationStructureType::TopLevel, "Acceleration structure is not TLAS");

    const VulkanAccelerationStructure& native_tlas = VulkanContext.device->get_resources().get(tlas);
    const VulkanBufferResource& native_instances = static_cast<const VulkanBufferResource&>(*instances_view.buffer);
    const VulkanBufferResource& native_scratch = static_cast<const VulkanBufferResource&>(*scratch_view.buffer);

    VkAccelerationStructureGeometryKHR geometry = native_tlas.get_geometry();
    const VkAccelerationStructureBuildRangeInfoKHR& build_range_info = native_tlas.get_build_range_info();

    // build_mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR => flags contains AllowUpdate
    MIZU_ASSERT(
        build_mode != VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR
            || (native_tlas.get_flags() & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR),
        "Tlas does not have the AllowUpdate flag");

    geometry.geometry.instances.data.deviceAddress =
        get_device_address(native_instances.handle()) + instances_view.desc.offset;

    VkAccelerationStructureBuildGeometryInfoKHR build_info{};
    build_info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    build_info.flags = native_tlas.get_flags();
    build_info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    build_info.mode = build_mode;
    build_info.geometryCount = 1;
    build_info.pGeometries = &geometry;
    build_info.scratchData.deviceAddress = get_device_address(native_scratch.handle()) + scratch_view.desc.offset;
    build_info.srcAccelerationStructure = native_tlas.handle();
    build_info.dstAccelerationStructure = native_tlas.handle();

    MIZU_ASSERT(
        instances.size() * sizeof(VkAccelerationStructureInstanceKHR) <= instances_view.desc.size,
        "Not enough space to store instances in instances buffer");

    // TODO: Temporal allocation bad bad :)
    std::vector<VkAccelerationStructureInstanceKHR> instances_data;

    for (uint32_t i = 0; i < instances.size(); ++i)
    {
        const AccelerationStructureInstanceData& data = instances[i];
        MIZU_ASSERT(data.blas.is_valid(), "Blas at index {} is invalid", i);

        VkTransformMatrixKHR vk_transform{};
        for (int32_t r = 0; r < 3; ++r)
        {
            for (int32_t c = 0; c < 4; ++c)
            {
                vk_transform.matrix[r][c] = data.transform[c][r];
            }
        }

        const VulkanAccelerationStructure& native_blas = VulkanContext.device->get_resources().get(data.blas);
        const VkDeviceAddress blas_address = get_device_address(native_blas.handle());

        VkAccelerationStructureInstanceKHR instance_data{};
        instance_data.transform = vk_transform;
        instance_data.instanceCustomIndex = i;
        instance_data.mask = 0xff;
        instance_data.instanceShaderBindingTableRecordOffset = 0;
        instance_data.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        instance_data.accelerationStructureReference = blas_address;

        instances_data.push_back(instance_data);
    }

    const uint8_t* instances_data_ptr = reinterpret_cast<const uint8_t*>(instances_data.data());
    native_instances.set_data(
        instances_data_ptr,
        instances_data.size() * sizeof(VkAccelerationStructureInstanceKHR),
        instances_view.desc.offset);

    const VkAccelerationStructureBuildRangeInfoKHR* build_range = &build_range_info;
    vkCmdBuildAccelerationStructuresKHR(command, 1, &build_info, &build_range);
}

void VulkanCommandBuffer::build_tlas(
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view) const
{
    build_tlas_internal(
        m_command_buffer,
        tlas,
        instances,
        instances_view,
        scratch_view,
        VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR);
}

void VulkanCommandBuffer::update_tlas(
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view) const
{
    build_tlas_internal(
        m_command_buffer,
        tlas,
        instances,
        instances_view,
        scratch_view,
        VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR);
}

void VulkanCommandBuffer::fill_buffer(const BufferResource& buffer, uint64_t size, uint64_t offset, uint32_t data) const
{
    MIZU_ASSERT(!m_render_pass_active, "Can't call fill_buffer when a render pass is active");

    MIZU_ASSERT(
        offset + size <= buffer.get_size(),
        "offset + size ({}) is larger than the buffer total size ({}))",
        offset + size,
        buffer.get_size());
    MIZU_ASSERT(size > 0, "Size must be greater than 0");
    MIZU_ASSERT(offset % 4 == 0, "Offset must be a multiple of 4");
    MIZU_ASSERT(size % 4 == 0, "Size must be a multiple of 4");

    MIZU_ASSERT(
        buffer.get_usage() & BufferUsageBits::TransferDst,
        "Buffer must have been created with BufferUsageBits::TransferDst usage");
    // Not required by the api, but required to keep same api between dx12 and vulkan
    MIZU_ASSERT(
        buffer.get_usage() & BufferUsageBits::UnorderedAccess,
        "Buffer must have been created with BufferUsageBits::UnorderedAccess usage");

    const VulkanBufferResource& native_buffer = static_cast<const VulkanBufferResource&>(buffer);

    CommandBuffer::transition_resource(
        buffer, BufferResourceState::UnorderedAccess, BufferResourceState::TransferDst, size, offset);

    vkCmdFillBuffer(m_command_buffer, native_buffer.handle(), offset, size, data);

    CommandBuffer::transition_resource(
        buffer, BufferResourceState::TransferDst, BufferResourceState::UnorderedAccess, size, offset);
}

void VulkanCommandBuffer::begin_gpu_marker(std::string_view label)
{
    VK_DEBUG_BEGIN_GPU_MARKER(m_command_buffer, label);

#if MIZU_PROFILING_ENABLED
    if (m_tracy_ctx != nullptr)
    {
        m_profiling_zones.emplace(
            m_tracy_ctx,
            __LINE__,
            __FILE__,
            std::strlen(__FILE__),
            __func__,
            std::strlen(__func__),
            label.data(),
            label.size(),
            m_command_buffer,
            true);
    }
#endif
}

void VulkanCommandBuffer::end_gpu_marker()
{
#if MIZU_PROFILING_ENABLED
    if (m_tracy_ctx != nullptr)
    {
        MIZU_ASSERT(!m_profiling_zones.empty(), "end_gpu_marker called without a matching begin_gpu_marker");
        m_profiling_zones.pop();
    }
#endif

    VK_DEBUG_END_GPU_MARKER(m_command_buffer);
}

} // namespace Mizu::Vulkan
