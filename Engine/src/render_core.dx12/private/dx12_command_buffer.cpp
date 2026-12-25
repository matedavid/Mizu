#include "dx12_command_buffer.h"

#include <cstring>

#include "base/debug/assert.h"
#include "base/debug/logging.h"
#include "base/math/math.h"

#include "dx12_acceleration_structure.h"
#include "dx12_buffer_resource.h"
#include "dx12_context.h"
#include "dx12_debug.h"
#include "dx12_image_resource.h"
#include "dx12_pipeline.h"
#include "dx12_resource_view.h"
#include "dx12_types.h"

namespace Mizu::Dx12
{

static_assert(
    sizeof(DrawIndirectCommand) == sizeof(D3D12_DRAW_ARGUMENTS) + offsetof(DrawIndirectCommand, vertex_count),
    "DrawIndirectCommand must be a D3D12_DRAW_ARGUMENTS prefixed by draw_index");

static_assert(
    sizeof(DrawIndexedIndirectCommand)
        == sizeof(D3D12_DRAW_INDEXED_ARGUMENTS) + offsetof(DrawIndexedIndirectCommand, index_count),
    "DrawIndexedIndirectCommand must be a D3D12_DRAW_INDEXED_ARGUMENTS prefixed by draw_index");

Dx12CommandBuffer::Dx12CommandBuffer(CommandBufferType type) : m_type(type)
{
    m_allocation = Dx12Context.device->allocate_command_list(m_type);
    m_command_list = m_allocation.command_list;

#if MIZU_PROFILING_ENABLED
    m_tracy_ctx = Dx12Context.device->get_native_queue(m_type).get_tracy_context();
#endif
}

Dx12CommandBuffer::~Dx12CommandBuffer()
{
    Dx12Context.device->free_command_list(m_allocation, m_type);
}

void Dx12CommandBuffer::begin()
{
    DX12_CHECK(m_allocation.command_allocator->Reset());
    DX12_CHECK(m_command_list->Reset(m_allocation.command_allocator, nullptr));

#if MIZU_DX12_VALIDATIONS_ENABLED
    m_debug_bound_vertex_buffer = {};
    m_debug_bound_index_buffer = {};
#endif

    Dx12Context.descriptor_manager->set_descriptor_heaps(m_command_list);
}

void Dx12CommandBuffer::end()
{
    m_bound_pipeline = {};

#if MIZU_DX12_VALIDATIONS_ENABLED
    m_debug_bound_vertex_buffer = {};
    m_debug_bound_index_buffer = {};
#endif

#if MIZU_PROFILING_ENABLED
    MIZU_ASSERT(m_profiling_zones.empty(), "Command buffer ended with {} open gpu markers", m_profiling_zones.size());
#endif

    DX12_CHECK(m_command_list->Close());
}

void Dx12CommandBuffer::bind_descriptor_set(DescriptorSetHandle descriptor_set, uint32_t set)
{
    MIZU_ASSERT(m_bound_pipeline.is_valid(), "Can't bind resource group because no pipeline has been bound");

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);
    const Dx12RootSignatureInfo& root_signature_info = native_pipeline.get_root_signature_info();
    const Dx12DescriptorSet& native_descriptor_set = Dx12Context.device->get_resources().get(descriptor_set);

    MIZU_ASSERT(set < MAX_DESCRIPTOR_SET_COUNT, "Descriptor set index {} exceeds MAX_DESCRIPTOR_SET_COUNT", set);

    const uint32_t resource_param_idx = root_signature_info.resource_root_param_index[set];
    if (resource_param_idx != Dx12RootSignatureInfo::INVALID_ROOT_PARAM_INDEX)
    {
        const D3D12_GPU_DESCRIPTOR_HANDLE resource_gpu_handle = native_descriptor_set.get_resource_gpu_handle();

        switch (native_pipeline.get_pipeline_type())
        {
        case PipelineType::Graphics:
            m_command_list->SetGraphicsRootDescriptorTable(resource_param_idx, resource_gpu_handle);
            break;
        case PipelineType::Compute:
            m_command_list->SetComputeRootDescriptorTable(resource_param_idx, resource_gpu_handle);
            break;
        case PipelineType::RayTracing:
            m_command_list->SetComputeRootDescriptorTable(resource_param_idx, resource_gpu_handle);
            break;
        }
    }

    if (native_descriptor_set.get_sampler_allocation().count > 0)
    {
        const D3D12_GPU_DESCRIPTOR_HANDLE sampler_gpu_handle = native_descriptor_set.get_sampler_gpu_handle();

        const uint32_t sampler_param_idx = root_signature_info.sampler_root_param_index[set];
        MIZU_ASSERT(
            sampler_param_idx != Dx12RootSignatureInfo::INVALID_ROOT_PARAM_INDEX,
            "No sampler root parameter found for descriptor set {}",
            set);

        switch (native_pipeline.get_pipeline_type())
        {
        case PipelineType::Graphics:
            m_command_list->SetGraphicsRootDescriptorTable(sampler_param_idx, sampler_gpu_handle);
            break;
        case PipelineType::Compute:
            m_command_list->SetComputeRootDescriptorTable(sampler_param_idx, sampler_gpu_handle);
            break;
        case PipelineType::RayTracing:
            m_command_list->SetComputeRootDescriptorTable(sampler_param_idx, sampler_gpu_handle);
            break;
        }
    }
}

void Dx12CommandBuffer::push_constant(uint32_t size, const void* data) const
{
    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);
    const Dx12RootSignatureInfo& root_signature_info = native_pipeline.get_root_signature_info();
    const uint32_t num_32bit_values = (size + 3) / 4;

    switch (native_pipeline.get_pipeline_type())
    {
    case PipelineType::Graphics:
        m_command_list->SetGraphicsRoot32BitConstants(
            root_signature_info.root_constant_offset, num_32bit_values, data, 0);
        break;
    case PipelineType::Compute:
        m_command_list->SetComputeRoot32BitConstants(
            root_signature_info.root_constant_offset, num_32bit_values, data, 0);
        break;
    case PipelineType::RayTracing:
        m_command_list->SetComputeRoot32BitConstants(
            root_signature_info.root_constant_offset, num_32bit_values, data, 0);
        break;
    }
}

void Dx12CommandBuffer::begin_render_pass(const RenderPassInfo& info)
{
    MIZU_ASSERT(!m_render_pass_active, "Can't begin render pass when another render pass is currently bound");

    inplace_vector<D3D12_RENDER_PASS_RENDER_TARGET_DESC, MAX_FRAMEBUFFER_COLOR_ATTACHMENTS> color_attachments;
    D3D12_RENDER_PASS_DEPTH_STENCIL_DESC depth_stencil_attachment;

    for (const FramebufferAttachment& attachment : info.color_attachments)
    {
        const ImageResourceView& rtv = attachment.rtv;
        MIZU_ASSERT(rtv.image != nullptr, "Invalid image in rtv");

        Dx12ImageResource& native_rtv_image = static_cast<Dx12ImageResource&>(*rtv.image);

        const Dx12ImageResourceView internal_rtv = native_rtv_image.as_rtv(rtv.desc);
        MIZU_ASSERT(!is_depth_format(internal_rtv.format), "Can't use a rtv with a depth format as a color attachment");

        D3D12_RENDER_PASS_BEGINNING_ACCESS beginning_access{};
        beginning_access.Type = get_dx12_load_operation(attachment.load_operation);

        if (attachment.load_operation == LoadOperation::Clear)
        {
            beginning_access.Clear.ClearValue.Format = get_dx12_image_format(internal_rtv.format);
            beginning_access.Clear.ClearValue.Color[0] = attachment.clear_value.r;
            beginning_access.Clear.ClearValue.Color[1] = attachment.clear_value.g;
            beginning_access.Clear.ClearValue.Color[2] = attachment.clear_value.b;
            beginning_access.Clear.ClearValue.Color[3] = attachment.clear_value.a;
        }

        D3D12_RENDER_PASS_ENDING_ACCESS ending_access{};
        ending_access.Type = get_dx12_store_operation(attachment.store_operation);

        D3D12_RENDER_PASS_RENDER_TARGET_DESC color_attachment_desc{};
        color_attachment_desc.cpuDescriptor = internal_rtv.handle;
        color_attachment_desc.BeginningAccess = beginning_access;
        color_attachment_desc.EndingAccess = ending_access;
        color_attachments.push_back(color_attachment_desc);
    }

    bool read_only_depth = false;
    bool read_only_stencil = false;

    if (info.depth_stencil_attachment.has_value())
    {
        const FramebufferAttachment& attachment = *info.depth_stencil_attachment;

        read_only_depth = attachment.read_only;

        const ImageResourceView& rtv = attachment.rtv;
        MIZU_ASSERT(rtv.image != nullptr, "Invalid image in rtv");

        Dx12ImageResource& native_rtv_image = static_cast<Dx12ImageResource&>(*rtv.image);

        const Dx12ImageResourceView internal_rtv = native_rtv_image.as_rtv(rtv.desc, attachment.read_only);
        MIZU_ASSERT(
            is_depth_format(internal_rtv.format), "Can't use a rtv with a non depth format as a depth attachment");

        depth_stencil_attachment.cpuDescriptor = internal_rtv.handle;

        D3D12_RENDER_PASS_BEGINNING_ACCESS depth_beginning_access{};
        depth_beginning_access.Type = get_dx12_load_operation(attachment.load_operation);

        if (attachment.load_operation == LoadOperation::Clear)
        {
            depth_beginning_access.Clear.ClearValue.Format = get_dx12_image_format(internal_rtv.format);
            depth_beginning_access.Clear.ClearValue.DepthStencil.Depth = attachment.clear_value.r;
        }

        D3D12_RENDER_PASS_ENDING_ACCESS depth_ending_access{};
        depth_ending_access.Type = get_dx12_store_operation(attachment.store_operation);

        depth_stencil_attachment.DepthBeginningAccess = depth_beginning_access;
        depth_stencil_attachment.DepthEndingAccess = depth_ending_access;
        // TODO: stencils
        depth_stencil_attachment.StencilBeginningAccess.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS;
        depth_stencil_attachment.StencilEndingAccess.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS;
    }

    D3D12_RENDER_PASS_FLAGS render_pass_flags = D3D12_RENDER_PASS_FLAG_NONE;
    if (read_only_depth)
        render_pass_flags |= D3D12_RENDER_PASS_FLAG_BIND_READ_ONLY_DEPTH;
    if (read_only_stencil)
        render_pass_flags |= D3D12_RENDER_PASS_FLAG_BIND_READ_ONLY_STENCIL;

    m_command_list->BeginRenderPass(
        static_cast<uint32_t>(color_attachments.size()),
        color_attachments.data(),
        info.depth_stencil_attachment.has_value() ? &depth_stencil_attachment : nullptr,
        render_pass_flags);

    const glm::uvec2 extent = get_render_pass_extent(info);

    set_viewport(Viewport{.width = static_cast<float>(extent.x), .height = static_cast<float>(extent.y)});
    set_scissor(Scissor{.width = extent.x, .height = extent.y});

    m_render_pass_active = true;
}

void Dx12CommandBuffer::end_render_pass()
{
    m_command_list->EndRenderPass();

    m_render_pass_active = false;
    m_bound_pipeline = {};
}

void Dx12CommandBuffer::set_viewport(const Viewport& viewport)
{
    D3D12_VIEWPORT dx12_viewport{};
    dx12_viewport.TopLeftX = viewport.x;
    dx12_viewport.TopLeftY = viewport.y;
    dx12_viewport.Width = viewport.width;
    dx12_viewport.Height = viewport.height;
    dx12_viewport.MinDepth = viewport.min_depth;
    dx12_viewport.MaxDepth = viewport.max_depth;

    m_command_list->RSSetViewports(1, &dx12_viewport);
}

void Dx12CommandBuffer::set_scissor(const Scissor& scissor)
{
    D3D12_RECT dx12_scissor{};
    dx12_scissor.left = static_cast<LONG>(scissor.x);
    dx12_scissor.top = static_cast<LONG>(scissor.y);
    dx12_scissor.right = static_cast<LONG>(scissor.x + static_cast<int32_t>(scissor.width));
    dx12_scissor.bottom = static_cast<LONG>(scissor.y + static_cast<int32_t>(scissor.height));

    m_command_list->RSSetScissorRects(1, &dx12_scissor);
}

void Dx12CommandBuffer::bind_pipeline(PipelineHandle pipeline)
{
#if MIZU_DX12_VALIDATIONS_ENABLED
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

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);

    switch (native_pipeline.get_pipeline_type())
    {
    case PipelineType::Graphics:
        m_command_list->SetGraphicsRootSignature(native_pipeline.get_root_signature());

        // The draw index root constant could not be written if indirect drawing isn't used. Initialize it to 0 here so
        // that any shader that uses it does not read uninitialized data.
        m_command_list->SetGraphicsRoot32BitConstant(
            native_pipeline.get_root_signature_info().draw_indirect_index_root_param_index, 0, 0);

        // TODO: Should probably depend on the topology of the GraphicsPipeline, not sure if I have that option in the
        // GraphicsPipeline creation.
        m_command_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        break;
    case PipelineType::Compute:
        m_command_list->SetComputeRootSignature(native_pipeline.get_root_signature());
        break;
    case PipelineType::RayTracing:
        m_command_list->SetComputeRootSignature(native_pipeline.get_root_signature());
        break;
    }

    if (native_pipeline.get_pipeline_type() == PipelineType::RayTracing)
    {
        m_command_list->SetPipelineState1(native_pipeline.get_ray_tracing_state_object());
    }
    else
    {
        m_command_list->SetPipelineState(native_pipeline.handle());
    }
}

void Dx12CommandBuffer::bind_vertex_buffer(BufferHandle vertex_buffer, uint64_t offset)
{
    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(vertex_buffer);
    MIZU_ASSERT(
        native_buffer.get_usage() & BufferUsageBits::VertexBuffer,
        "Can't bind a vertex buffer that doesn't have the VertexBuffer usage flag");
    MIZU_ASSERT(offset <= native_buffer.get_size(), "Vertex buffer offset and size exceed buffer bounds");

#if MIZU_DX12_VALIDATIONS_ENABLED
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

    D3D12_VERTEX_BUFFER_VIEW vertex_buffer_view{};
    vertex_buffer_view.BufferLocation = native_buffer.get_gpu_address() + offset;
    vertex_buffer_view.SizeInBytes = static_cast<uint32_t>(native_buffer.get_size() - offset);
    vertex_buffer_view.StrideInBytes = static_cast<uint32_t>(native_buffer.get_stride());

    m_command_list->IASetVertexBuffers(0, 1, &vertex_buffer_view);
}

void Dx12CommandBuffer::bind_index_buffer(BufferHandle index_buffer, IndexBufferFormat format, uint64_t offset)
{
    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(index_buffer);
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

#if MIZU_DX12_VALIDATIONS_ENABLED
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

    D3D12_INDEX_BUFFER_VIEW index_buffer_view{};
    index_buffer_view.BufferLocation = native_buffer.get_gpu_address() + offset;
    index_buffer_view.SizeInBytes = static_cast<uint32_t>(native_buffer.get_size() - offset);
    index_buffer_view.Format = get_dx12_index_format(format);

    m_command_list->IASetIndexBuffer(&index_buffer_view);
}

void Dx12CommandBuffer::draw(
    uint32_t vertex_count,
    uint32_t first_vertex,
    uint32_t instance_count,
    uint32_t first_instance)
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw because no graphics pipeline has been bound");

#if MIZU_DX12_VALIDATIONS_ENABLED
    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);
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

    m_command_list->DrawInstanced(vertex_count, instance_count, first_vertex, first_instance);
}

void Dx12CommandBuffer::draw_indexed(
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

#if MIZU_DX12_VALIDATIONS_ENABLED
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

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);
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

    m_command_list->DrawIndexedInstanced(index_count, instance_count, first_index, first_vertex, first_instance);
}

void Dx12CommandBuffer::draw_indirect(
    BufferHandle buffer,
    uint64_t offset,
    uint32_t draw_count,
    [[maybe_unused]] uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indirect because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indirect because no graphics pipeline has been bound");

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(
            m_debug_bound_vertex_buffer.is_bound, "Can't draw_indirect because no vertex buffer has been bound");
    }

    MIZU_ASSERT(
        stride == sizeof(DrawIndirectCommand),
        "stride must be equal to sizeof(DrawIndirectCommand), the command signature has a fixed stride");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
#endif

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);

    ID3D12CommandSignature* command_signature = native_pipeline.get_draw_indirect_command_signature();
    m_command_list->ExecuteIndirect(command_signature, draw_count, native_buffer.handle(), offset, nullptr, 0);
}

void Dx12CommandBuffer::draw_indirect_count(
    BufferHandle buffer,
    uint64_t offset,
    BufferHandle count_buffer,
    uint64_t count_buffer_offset,
    uint32_t max_draw_count,
    [[maybe_unused]] uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indirect_count because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indirect_count because no graphics pipeline has been bound");

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(
            m_debug_bound_vertex_buffer.is_bound, "Can't draw_indirect_count because no vertex buffer has been bound");
    }

    MIZU_ASSERT(
        stride == sizeof(DrawIndirectCommand),
        "stride must be equal to sizeof(DrawIndirectCommand), the command signature has a fixed stride");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
    MIZU_ASSERT(count_buffer_offset % 4 == 0, "count_buffer_offset must be a multiple of 4");
#endif

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);
    const Dx12BufferResource& native_count_buffer = Dx12Context.device->get_resources().get(count_buffer);

    ID3D12CommandSignature* command_signature = native_pipeline.get_draw_indirect_command_signature();
    m_command_list->ExecuteIndirect(
        command_signature,
        max_draw_count,
        native_buffer.handle(),
        offset,
        native_count_buffer.handle(),
        count_buffer_offset);
}

void Dx12CommandBuffer::draw_indexed_indirect(
    BufferHandle buffer,
    uint64_t offset,
    uint32_t draw_count,
    [[maybe_unused]] uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indexed_indirect because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indexed_indirect because no graphics pipeline has been bound");

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw_indexed because no vertex buffer has been bound");
    }
    MIZU_ASSERT(m_debug_bound_index_buffer.is_bound, "Can't draw_indexed because no index buffer has been bound");
#endif

#if MIZU_DX12_VALIDATIONS_ENABLED
    MIZU_ASSERT(
        stride == sizeof(DrawIndexedIndirectCommand),
        "stride must be equal to sizeof(DrawIndexedIndirectCommand), the command signature has a fixed stride");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
#endif

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);

    ID3D12CommandSignature* command_signature = native_pipeline.get_draw_indexed_indirect_command_signature();
    m_command_list->ExecuteIndirect(command_signature, draw_count, native_buffer.handle(), offset, nullptr, 0);
}

void Dx12CommandBuffer::draw_indexed_indirect_count(
    BufferHandle buffer,
    uint64_t offset,
    BufferHandle count_buffer,
    uint64_t count_buffer_offset,
    uint32_t max_draw_count,
    [[maybe_unused]] uint32_t stride) const
{
    MIZU_ASSERT(m_render_pass_active, "Can't draw_indexed_indirect_count because no RenderPass is active");
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::Graphics,
        "Can't draw_indexed_indirect_count because no graphics pipeline has been bound");

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (native_pipeline.has_vertex_input())
    {
        MIZU_ASSERT(m_debug_bound_vertex_buffer.is_bound, "Can't draw_indexed because no vertex buffer has been bound");
    }
    MIZU_ASSERT(m_debug_bound_index_buffer.is_bound, "Can't draw_indexed because no index buffer has been bound");
#endif

#if MIZU_DX12_VALIDATIONS_ENABLED
    MIZU_ASSERT(
        stride == sizeof(DrawIndexedIndirectCommand),
        "stride must be equal to sizeof(DrawIndexedIndirectCommand), the command signature has a fixed stride");
    MIZU_ASSERT(offset % 4 == 0, "offset must be a multiple of 4");
    MIZU_ASSERT(count_buffer_offset % 4 == 0, "count_buffer_offset must be a multiple of 4");
#endif

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);
    const Dx12BufferResource& native_count_buffer = Dx12Context.device->get_resources().get(count_buffer);

    ID3D12CommandSignature* command_signature = native_pipeline.get_draw_indexed_indirect_command_signature();
    m_command_list->ExecuteIndirect(
        command_signature,
        max_draw_count,
        native_buffer.handle(),
        offset,
        native_count_buffer.handle(),
        count_buffer_offset);
}

void Dx12CommandBuffer::dispatch(glm::uvec3 group_count) const
{
    // TODO: Also check that is a compute pipeline
    MIZU_ASSERT(m_bound_pipeline.is_valid(), "Can't draw_indexed_instance because no compute pipeline has been bound");

    m_command_list->Dispatch(group_count.x, group_count.y, group_count.z);
}

void Dx12CommandBuffer::trace_rays(glm::uvec3 dimensions) const
{
    MIZU_ASSERT(
        m_bound_pipeline.is_valid() && m_bound_pipeline->get_pipeline_type() == PipelineType::RayTracing,
        "Can't trace_rays because no ray tracing pipeline has been bound");

#if MIZU_DX12_VALIDATIONS_ENABLED
    MIZU_ASSERT(
        dimensions.x > 0 && dimensions.y > 0 && dimensions.z > 0, "trace_rays dimensions must be greater than 0");

    // D3D12 limits the total number of rays dispatched (Width * Height * Depth) to 2^30.
    constexpr uint64_t MAX_DISPATCH_RAYS_COUNT = 1ull << 30;
    MIZU_ASSERT(
        static_cast<uint64_t>(dimensions.x) * dimensions.y * dimensions.z <= MAX_DISPATCH_RAYS_COUNT,
        "trace_rays dimensions exceed the D3D12 limit of 2^30 total rays");
#endif

    const Dx12Pipeline& native_pipeline = Dx12Context.device->get_resources().get(m_bound_pipeline);
    const D3D12_DISPATCH_RAYS_DESC dispatch_desc =
        native_pipeline.get_dispatch_rays_desc(dimensions.x, dimensions.y, dimensions.z);
    m_command_list->DispatchRays(&dispatch_desc);
}

static std::optional<D3D12_BUFFER_BARRIER> get_dx12_barrier(const BufferTransitionInfo& info, CommandBufferType type)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    // In D3D12, cross-queue ownership transfer is handled by fences, not paired barriers.
    // The release side performs the full layout transition; the acquire side is a no-op.
    if (info.transition_mode == ResourceTransitionMode::Acquire)
        return std::nullopt;

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(info.buffer);

    const auto get_shader_sync = [&]() -> D3D12_BARRIER_SYNC {
        D3D12_BARRIER_SYNC sync = D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_RAYTRACING;
        // In d3d12, it's valid to access (and write into a uav from) a pixel shader.
        if (type == CommandBufferType::Graphics)
            sync |= D3D12_BARRIER_SYNC_PIXEL_SHADING;

        return sync;
    };

    const auto get_dx12_barrier_sync = [&](BufferResourceState state) -> D3D12_BARRIER_SYNC {
        switch (state)
        {
        case BufferResourceState::Undefined:
            return D3D12_BARRIER_SYNC_NONE;
        case BufferResourceState::ShaderReadOnly:
            return get_shader_sync();
        case BufferResourceState::UnorderedAccess:
            return get_shader_sync();
        case BufferResourceState::TransferSrc:
            return D3D12_BARRIER_SYNC_COPY;
        case BufferResourceState::TransferDst:
            return D3D12_BARRIER_SYNC_COPY;
        case BufferResourceState::AccelStructScratch:
        case BufferResourceState::AccelStructBuildInput:
            return D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE;
        case BufferResourceState::IndirectArgument:
            return D3D12_BARRIER_SYNC_EXECUTE_INDIRECT;
        }
    };

    const auto get_dx12_barrier_access = [&](BufferResourceState state) -> D3D12_BARRIER_ACCESS {
        switch (state)
        {
        case BufferResourceState::Undefined:
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        case BufferResourceState::ShaderReadOnly: {
            D3D12_BARRIER_ACCESS shader_resource_access = D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
            if (native_buffer.get_usage() & BufferUsageBits::ConstantBuffer)
                shader_resource_access |= D3D12_BARRIER_ACCESS_CONSTANT_BUFFER;
            if (native_buffer.get_usage() & BufferUsageBits::VertexBuffer)
                shader_resource_access |= D3D12_BARRIER_ACCESS_VERTEX_BUFFER;
            if (native_buffer.get_usage() & BufferUsageBits::IndexBuffer)
                shader_resource_access |= D3D12_BARRIER_ACCESS_INDEX_BUFFER;

            return shader_resource_access;
        }
        case BufferResourceState::UnorderedAccess:
            return D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
        case BufferResourceState::TransferSrc:
            return D3D12_BARRIER_ACCESS_COPY_SOURCE;
        case BufferResourceState::TransferDst:
            return D3D12_BARRIER_ACCESS_COPY_DEST;
        case BufferResourceState::AccelStructScratch:
            return D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
        case BufferResourceState::AccelStructBuildInput:
            return D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        case BufferResourceState::IndirectArgument:
            return D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT;
        }
    };

    const D3D12_BARRIER_SYNC sync_before = get_dx12_barrier_sync(info.old_state);
    const D3D12_BARRIER_SYNC sync_after = get_dx12_barrier_sync(info.new_state);

    const D3D12_BARRIER_ACCESS access_before = get_dx12_barrier_access(info.old_state);
    const D3D12_BARRIER_ACCESS access_after = get_dx12_barrier_access(info.new_state);

    D3D12_BUFFER_BARRIER buffer_barrier{};
    buffer_barrier.SyncBefore = sync_before;
    buffer_barrier.SyncAfter = sync_after;
    buffer_barrier.AccessBefore = access_before;
    buffer_barrier.AccessAfter = access_after;
    buffer_barrier.pResource = native_buffer.handle();
    buffer_barrier.Offset = info.offset;
    buffer_barrier.Size = info.size;

    return buffer_barrier;
}

static std::optional<D3D12_TEXTURE_BARRIER> get_dx12_barrier(const ImageTransitionInfo& info, CommandBufferType type)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    const Dx12ImageResource& native_image = static_cast<const Dx12ImageResource&>(info.image);

    const auto get_shader_sync = [&]() -> D3D12_BARRIER_SYNC {
        D3D12_BARRIER_SYNC sync = D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_RAYTRACING;
        // In d3d12, it's valid to access (and write into a uav from) a pixel shader.
        if (type == CommandBufferType::Graphics)
            sync |= D3D12_BARRIER_SYNC_PIXEL_SHADING;

        return sync;
    };

    const auto get_dx12_barrier_sync = [&](ImageResourceState state) -> D3D12_BARRIER_SYNC {
        switch (state)
        {
        case ImageResourceState::Undefined:
            return D3D12_BARRIER_SYNC_NONE;
        case ImageResourceState::ShaderReadOnly:
            return get_shader_sync();
        case ImageResourceState::UnorderedAccess:
            return get_shader_sync();
        case ImageResourceState::TransferSrc:
            return D3D12_BARRIER_SYNC_COPY;
        case ImageResourceState::TransferDst:
            return D3D12_BARRIER_SYNC_COPY;
        case ImageResourceState::ColorAttachment:
            return D3D12_BARRIER_SYNC_RENDER_TARGET;
        case ImageResourceState::DepthStencilAttachment:
            return D3D12_BARRIER_SYNC_DEPTH_STENCIL;
        case ImageResourceState::DepthStencilReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return D3D12_BARRIER_SYNC_DEPTH_STENCIL | D3D12_BARRIER_SYNC_PIXEL_SHADING
                       | D3D12_BARRIER_SYNC_COMPUTE_SHADING;
            }
            return D3D12_BARRIER_SYNC_COMPUTE_SHADING;
        case ImageResourceState::Present:
            return D3D12_BARRIER_SYNC_NONE;
        }
    };

    const auto get_dx12_barrier_access = [&](ImageResourceState state) -> D3D12_BARRIER_ACCESS {
        switch (state)
        {
        case ImageResourceState::Undefined:
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        case ImageResourceState::ShaderReadOnly:
            return D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        case ImageResourceState::UnorderedAccess:
            return D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
        case ImageResourceState::TransferSrc:
            return D3D12_BARRIER_ACCESS_COPY_SOURCE;
        case ImageResourceState::TransferDst:
            return D3D12_BARRIER_ACCESS_COPY_DEST;
        case ImageResourceState::ColorAttachment:
            return D3D12_BARRIER_ACCESS_RENDER_TARGET;
        case ImageResourceState::DepthStencilAttachment:
            return D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE;
        case ImageResourceState::DepthStencilReadOnly:
            if (type == CommandBufferType::Graphics)
            {
                return D3D12_BARRIER_ACCESS_DEPTH_STENCIL_READ | D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
            }
            return D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        case ImageResourceState::Present:
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        }
    };

    D3D12_BARRIER_LAYOUT layout_before = get_dx12_image_barrier_layout(info.old_state);
    D3D12_BARRIER_LAYOUT layout_after = get_dx12_image_barrier_layout(info.new_state);

    D3D12_BARRIER_SYNC sync_before = get_dx12_barrier_sync(info.old_state);
    D3D12_BARRIER_SYNC sync_after = get_dx12_barrier_sync(info.new_state);

    D3D12_BARRIER_ACCESS access_before = get_dx12_barrier_access(info.old_state);
    D3D12_BARRIER_ACCESS access_after = get_dx12_barrier_access(info.new_state);

    if (info.transition_mode == ResourceTransitionMode::Release)
    {
        layout_after = D3D12_BARRIER_LAYOUT_COMMON;
        sync_after = D3D12_BARRIER_SYNC_NONE;
        access_after = D3D12_BARRIER_ACCESS_NO_ACCESS;
    }
    else if (info.transition_mode == ResourceTransitionMode::Acquire)
    {
        layout_before = D3D12_BARRIER_LAYOUT_COMMON;
        sync_before = D3D12_BARRIER_SYNC_NONE;
        access_before = D3D12_BARRIER_ACCESS_NO_ACCESS;
    }

    D3D12_BARRIER_SUBRESOURCE_RANGE subresource_range{};
    subresource_range.IndexOrFirstMipLevel = info.view_desc.mip_base;
    subresource_range.NumMipLevels = info.view_desc.mip_count;
    subresource_range.FirstArraySlice = info.view_desc.layer_base;
    subresource_range.NumArraySlices = info.view_desc.layer_count;
    subresource_range.FirstPlane = 0;
    subresource_range.NumPlanes = 1;

    D3D12_TEXTURE_BARRIER texture_barrier{};
    texture_barrier.LayoutBefore = layout_before;
    texture_barrier.LayoutAfter = layout_after;
    texture_barrier.SyncBefore = sync_before;
    texture_barrier.SyncAfter = sync_after;
    texture_barrier.AccessBefore = access_before;
    texture_barrier.AccessAfter = access_after;
    texture_barrier.pResource = native_image.handle();
    texture_barrier.Subresources = subresource_range;
    texture_barrier.Flags = info.old_state == ImageResourceState::Undefined ? D3D12_TEXTURE_BARRIER_FLAG_DISCARD
                                                                            : D3D12_TEXTURE_BARRIER_FLAG_NONE;

    return texture_barrier;
}

static std::optional<D3D12_BUFFER_BARRIER> get_dx12_barrier(
    const AccelerationStructureTransitionInfo& info,
    CommandBufferType)
{
    if (info.old_state == info.new_state && info.transition_mode == ResourceTransitionMode::Normal)
    {
        MIZU_LOG_WARNING("Old state and New state are the same");
        return std::nullopt;
    }

    // In D3D12, cross-queue ownership transfer is handled by fences, not paired barriers.
    // The release side performs the full transition; the acquire side is a no-op.
    if (info.transition_mode == ResourceTransitionMode::Acquire)
        return std::nullopt;

    const Dx12AccelerationStructure& native_as = Dx12Context.device->get_resources().get(info.accel_struct);

    const auto get_dx12_barrier_sync = [](AccelerationStructureResourceState state) -> D3D12_BARRIER_SYNC {
        switch (state)
        {
        case AccelerationStructureResourceState::Undefined:
            return D3D12_BARRIER_SYNC_NONE;
        case AccelerationStructureResourceState::AccelStructRead:
            return D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE | D3D12_BARRIER_SYNC_RAYTRACING;
        case AccelerationStructureResourceState::AccelStructWrite:
            return D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE;
        }
    };

    const auto get_dx12_barrier_access = [](AccelerationStructureResourceState state) -> D3D12_BARRIER_ACCESS {
        switch (state)
        {
        case AccelerationStructureResourceState::Undefined:
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        case AccelerationStructureResourceState::AccelStructRead:
            return D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ;
        case AccelerationStructureResourceState::AccelStructWrite:
            return D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE;
        }
    };

    D3D12_BUFFER_BARRIER buffer_barrier{};
    buffer_barrier.SyncBefore = get_dx12_barrier_sync(info.old_state);
    buffer_barrier.SyncAfter = get_dx12_barrier_sync(info.new_state);
    buffer_barrier.AccessBefore = get_dx12_barrier_access(info.old_state);
    buffer_barrier.AccessAfter = get_dx12_barrier_access(info.new_state);
    buffer_barrier.pResource = Dx12Context.device->get_resources().get(native_as.get_as_buffer()).handle();
    buffer_barrier.Offset = 0;
    buffer_barrier.Size = UINT64_MAX;

    return buffer_barrier;
}

void Dx12CommandBuffer::transition_resource(const BufferTransitionInfo& info) const
{
    const std::optional<D3D12_BUFFER_BARRIER> buffer_barrier = get_dx12_barrier(info, m_type);
    if (!buffer_barrier.has_value())
        return;

    D3D12_BARRIER_GROUP barrier_group{};
    barrier_group.Type = D3D12_BARRIER_TYPE_BUFFER;
    barrier_group.NumBarriers = 1;
    barrier_group.pBufferBarriers = &buffer_barrier.value();

    m_command_list->Barrier(1, &barrier_group);
}

void Dx12CommandBuffer::transition_resource(const ImageTransitionInfo& info) const
{
    const std::optional<D3D12_TEXTURE_BARRIER> texture_barrier = get_dx12_barrier(info, m_type);
    if (!texture_barrier.has_value())
        return;

    D3D12_BARRIER_GROUP barrier_group{};
    barrier_group.Type = D3D12_BARRIER_TYPE_TEXTURE;
    barrier_group.NumBarriers = 1;
    barrier_group.pTextureBarriers = &texture_barrier.value();

    m_command_list->Barrier(1, &barrier_group);
}

void Dx12CommandBuffer::transition_resource(const AccelerationStructureTransitionInfo& info) const
{
    const std::optional<D3D12_BUFFER_BARRIER> buffer_barrier = get_dx12_barrier(info, m_type);
    if (!buffer_barrier.has_value())
        return;

    D3D12_BARRIER_GROUP barrier_group{};
    barrier_group.Type = D3D12_BARRIER_TYPE_BUFFER;
    barrier_group.NumBarriers = 1;
    barrier_group.pBufferBarriers = &buffer_barrier.value();

    m_command_list->Barrier(1, &barrier_group);
}

void Dx12CommandBuffer::transition_resources(std::span<ResourceTransitionInfoT> infos) const
{
    constexpr size_t NUM_INPLACE_BARRIERS = 16;

    // TODO: Not good idea to be inplace_vectors, what if we have more? But this is to prevent dynamic allocation :)
    inplace_vector<D3D12_BUFFER_BARRIER, NUM_INPLACE_BARRIERS> buffer_barriers{};
    inplace_vector<D3D12_TEXTURE_BARRIER, NUM_INPLACE_BARRIERS> texture_barriers{};

    struct AddBarrierOperator
    {
        decltype(buffer_barriers)& buffer_barriers;
        decltype(texture_barriers)& texture_barriers;

        void operator()(const D3D12_BUFFER_BARRIER& barrier) const { buffer_barriers.push_back(barrier); }
        void operator()(const D3D12_TEXTURE_BARRIER& barrier) const { texture_barriers.push_back(barrier); }
    };

    AddBarrierOperator add_barrier{buffer_barriers, texture_barriers};

    for (const ResourceTransitionInfoT& info : infos)
    {
        std::visit(
            [&](const auto& value) {
                const auto barrier = get_dx12_barrier(value, m_type);

                if (barrier.has_value())
                {
                    add_barrier(*barrier);
                }
            },
            info);
    }

    inplace_vector<D3D12_BARRIER_GROUP, 2> barrier_groups{};

    if (!buffer_barriers.empty())
    {
        D3D12_BARRIER_GROUP barrier_group{};
        barrier_group.Type = D3D12_BARRIER_TYPE_BUFFER;
        barrier_group.NumBarriers = static_cast<uint32_t>(buffer_barriers.size());
        barrier_group.pBufferBarriers = buffer_barriers.data();

        barrier_groups.push_back(barrier_group);
    }

    if (!texture_barriers.empty())
    {
        D3D12_BARRIER_GROUP barrier_group{};
        barrier_group.Type = D3D12_BARRIER_TYPE_TEXTURE;
        barrier_group.NumBarriers = static_cast<uint32_t>(texture_barriers.size());
        barrier_group.pTextureBarriers = texture_barriers.data();

        barrier_groups.push_back(barrier_group);
    }

    m_command_list->Barrier(static_cast<uint32_t>(barrier_groups.size()), barrier_groups.data());
}

void Dx12CommandBuffer::copy_buffer_to_buffer(
    BufferHandle source,
    BufferHandle dest,
    const CopyBufferToBufferInfo& info) const
{
    MIZU_ASSERT(info.size > 0, "Size of data to copy must be greater than 0");
    MIZU_ASSERT(info.src_offset + info.size <= source->get_size(), "Source offset and size exceed buffer size");
    MIZU_ASSERT(info.dst_offset + info.size <= dest->get_size(), "Destination offset and size exceed buffer size");

    const Dx12BufferResource& native_source = Dx12Context.device->get_resources().get(source);
    const Dx12BufferResource& native_dest = Dx12Context.device->get_resources().get(dest);

    m_command_list->CopyBufferRegion(
        native_dest.handle(), info.dst_offset, native_source.handle(), info.src_offset, info.size);
}

void Dx12CommandBuffer::copy_image_to_image(
    const ImageResource& source,
    const ImageResource& dest,
    const CopyImageToImageInfo& info) const
{
    const Dx12ImageResource& native_source = static_cast<const Dx12ImageResource&>(source);
    const Dx12ImageResource& native_dest = static_cast<const Dx12ImageResource&>(dest);

    const D3D12_TEXTURE_COPY_LOCATION src_location{
        .pResource = native_source.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
        .SubresourceIndex = calc_dx12_subresource_index(
            info.source_subresource_layers,
            native_source.get_description().num_mips,
            native_source.get_description().num_layers),
    };

    const D3D12_TEXTURE_COPY_LOCATION dst_location{
        .pResource = native_dest.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
        .SubresourceIndex = calc_dx12_subresource_index(
            info.dest_subresource_layers,
            native_dest.get_description().num_mips,
            native_dest.get_description().num_layers),
    };

    const D3D12_BOX src_box{
        .left = info.source_offset.x,
        .top = info.source_offset.y,
        .front = info.source_offset.z,
        .right = info.source_offset.x + info.extent.x,
        .bottom = info.source_offset.y + info.extent.y,
        .back = info.source_offset.z + info.extent.z,
    };

    m_command_list->CopyTextureRegion(
        &dst_location, info.dest_offset.x, info.dest_offset.y, info.dest_offset.z, &src_location, &src_box);
}

void Dx12CommandBuffer::copy_buffer_to_image(
    BufferHandle buffer,
    const ImageResource& image,
    const CopyBufferToImageInfo& info) const
{
    // TODO: Support layer_count > 1 (loop over layers, advance buffer offset by layer_stride each iteration)
    // TODO: Support block-compressed formats (row pitch must be calculated in blocks, not texels)

    const Dx12ImageResource& native_image = static_cast<const Dx12ImageResource&>(image);
    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);

    const uint32_t format_size = get_image_format_size(native_image.get_format());
    const uint32_t num_mips = native_image.get_description().num_mips;
    const uint32_t num_layers = native_image.get_description().num_layers;
    const uint32_t subresource_index = calc_dx12_subresource_index(info.image_subresource_layers, num_mips, num_layers);

    // If the caller specified a row length honor it.
    // Otherwise fall back to a tightly packed pitch.
    const uint32_t row_pitch =
        info.buffer_row_length != 0
            ? math::align_up_pow2(info.buffer_row_length * format_size, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT)
            : math::align_up_pow2(info.image_extent.x * format_size, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    native_image.get_copyable_footprints(&footprint, nullptr, nullptr, nullptr, subresource_index, 1);

    footprint.Offset = info.buffer_offset;
    footprint.Footprint.Width = info.image_extent.x;
    footprint.Footprint.Height = info.image_extent.y;
    footprint.Footprint.Depth = info.image_extent.z;
    footprint.Footprint.RowPitch = row_pitch;

    const D3D12_TEXTURE_COPY_LOCATION src_location{
        .pResource = native_buffer.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
        .PlacedFootprint = footprint,
    };

    const D3D12_TEXTURE_COPY_LOCATION dst_location{
        .pResource = native_image.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
        .SubresourceIndex = subresource_index,
    };

    m_command_list->CopyTextureRegion(
        &dst_location, info.image_offset.x, info.image_offset.y, info.image_offset.z, &src_location, nullptr);
}

void Dx12CommandBuffer::copy_image_to_buffer(
    const ImageResource& image,
    BufferHandle buffer,
    const CopyImageToBufferInfo& info) const
{
    const Dx12ImageResource& native_image = static_cast<const Dx12ImageResource&>(image);
    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);

    const uint32_t bytes_per_row = info.image_extent.x * get_image_format_size(native_image.get_format());
    const uint32_t row_pitch = math::align_up_pow2(bytes_per_row, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    native_image.get_copyable_footprints(&footprint, nullptr, nullptr, nullptr);

    footprint.Offset = info.buffer_offset;
    footprint.Footprint.Width = info.image_extent.x;
    footprint.Footprint.Height = info.image_extent.y;
    footprint.Footprint.Depth = info.image_extent.z;
    footprint.Footprint.RowPitch = row_pitch;

    const D3D12_BOX src_box{
        .left = info.image_offset.x,
        .top = info.image_offset.y,
        .front = info.image_offset.z,
        .right = info.image_offset.x + info.image_extent.x,
        .bottom = info.image_offset.y + info.image_extent.y,
        .back = info.image_offset.z + info.image_extent.z,
    };

    const D3D12_TEXTURE_COPY_LOCATION src_location{
        .pResource = native_image.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
        .SubresourceIndex = calc_dx12_subresource_index(
            info.image_subresource_layers, native_image.get_num_mips(), native_image.get_num_layers()),
    };

    const D3D12_TEXTURE_COPY_LOCATION dst_location{
        .pResource = native_buffer.handle(),
        .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
        .PlacedFootprint = footprint,
    };

    m_command_list->CopyTextureRegion(&dst_location, 0, 0, 0, &src_location, &src_box);
}

void Dx12CommandBuffer::build_blas(AccelerationStructureHandle blas, BufferHandle scratch_buffer) const
{
    MIZU_ASSERT(blas->get_type() == AccelerationStructureType::BottomLevel, "Acceleration structure is not BLAS");

    const Dx12AccelerationStructure& native_blas = Dx12Context.device->get_resources().get(blas);
    const Dx12BufferResource& native_scratch_buffer = Dx12Context.device->get_resources().get(scratch_buffer);

    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs = native_blas.get_inputs();
    const Dx12BufferResource& native_blas_buffer = Dx12Context.device->get_resources().get(native_blas.get_as_buffer());

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build_desc{};
    build_desc.DestAccelerationStructureData = native_blas_buffer.handle()->GetGPUVirtualAddress();
    build_desc.Inputs = inputs;
    build_desc.ScratchAccelerationStructureData = native_scratch_buffer.handle()->GetGPUVirtualAddress();

    m_command_list->BuildRaytracingAccelerationStructure(&build_desc, 0, nullptr);
}

static void build_tlas_internal(
    ID3D12GraphicsCommandList7* command_list,
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view,
    bool update)
{
    MIZU_ASSERT(tlas->get_type() == AccelerationStructureType::TopLevel, "Acceleration structure is not BLAS");

    const Dx12AccelerationStructure& native_tlas = Dx12Context.device->get_resources().get(tlas);
    const Dx12BufferResource& native_instances = Dx12Context.device->get_resources().get(instances_view.buffer);
    const Dx12BufferResource& native_scratch_buffer = Dx12Context.device->get_resources().get(scratch_view.buffer);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = native_tlas.get_inputs();
    const Dx12BufferResource& native_tlas_buffer = Dx12Context.device->get_resources().get(native_tlas.get_as_buffer());

    if (update)
    {
        MIZU_ASSERT(
            inputs.Flags & D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE,
            "Tlas does not have the AllowUpdate flag");
        inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
    }

    inputs.InstanceDescs = native_instances.handle()->GetGPUVirtualAddress() + instances_view.desc.offset;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build_desc{};
    build_desc.DestAccelerationStructureData = native_tlas_buffer.handle()->GetGPUVirtualAddress();
    build_desc.Inputs = inputs;
    build_desc.ScratchAccelerationStructureData =
        native_scratch_buffer.handle()->GetGPUVirtualAddress() + scratch_view.desc.offset;

    if (update)
        build_desc.SourceAccelerationStructureData = build_desc.DestAccelerationStructureData;

    MIZU_ASSERT(
        instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC) <= instances_view.desc.size,
        "Not enough space to store instances in instances buffer");

    // TODO: Temporal allocation bad bad :)
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances_data;

    for (uint32_t i = 0; i < instances.size(); ++i)
    {
        const AccelerationStructureInstanceData& data = instances[i];
        MIZU_ASSERT(data.blas.is_valid(), "Blas at index {} is invalid", i);

        const Dx12AccelerationStructure& native_blas = Dx12Context.device->get_resources().get(data.blas);

        D3D12_RAYTRACING_INSTANCE_DESC instance_desc{};

        for (int32_t r = 0; r < 3; ++r)
        {
            for (int32_t c = 0; c < 4; ++c)
            {
                instance_desc.Transform[r][c] = data.transform[c][r];
            }
        }

        instance_desc.InstanceID = i;
        instance_desc.InstanceMask = 0xff;
        instance_desc.InstanceContributionToHitGroupIndex = 0;
        instance_desc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
        instance_desc.AccelerationStructure =
            Dx12Context.device->get_resources().get(native_blas.get_as_buffer()).handle()->GetGPUVirtualAddress();

        instances_data.push_back(instance_desc);
    }

    const uint8_t* instances_data_ptr = reinterpret_cast<const uint8_t*>(instances_data.data());
    native_instances.set_data(
        instances_data_ptr, instances_data.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), instances_view.desc.offset);

    command_list->BuildRaytracingAccelerationStructure(&build_desc, 0, nullptr);
}

void Dx12CommandBuffer::build_tlas(
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view) const
{
    build_tlas_internal(m_command_list, tlas, instances, instances_view, scratch_view, false);
}

void Dx12CommandBuffer::update_tlas(
    AccelerationStructureHandle tlas,
    std::span<AccelerationStructureInstanceData> instances,
    const BufferResourceView& instances_view,
    const BufferResourceView& scratch_view) const
{
    build_tlas_internal(m_command_list, tlas, instances, instances_view, scratch_view, true);
}

void Dx12CommandBuffer::fill_buffer(BufferHandle buffer, uint64_t size, uint64_t offset, uint32_t data) const
{
    MIZU_ASSERT(!m_render_pass_active, "Can't call fill_buffer when a render pass is active");

    MIZU_ASSERT(
        offset + size <= buffer->get_size(),
        "offset + size ({}) is larger than the buffer total size ({}))",
        offset + size,
        buffer->get_size());
    MIZU_ASSERT(size > 0, "Size must be greater than 0");
    MIZU_ASSERT(offset % 4 == 0, "Offset must be a multiple of 4");
    MIZU_ASSERT(size % 4 == 0, "Size must be a multiple of 4");

    MIZU_ASSERT(
        buffer->get_usage() & BufferUsageBits::UnorderedAccess,
        "Buffer must have been created with BufferUsageBits::UnorderedAccess usage");
    // Not required by the api, but required to keep same api between dx12 and vulkan
    MIZU_ASSERT(
        buffer->get_usage() & BufferUsageBits::TransferDst,
        "Buffer must have been created with BufferUsageBits::TransferDst usage");

    const Dx12BufferResource& native_buffer = Dx12Context.device->get_resources().get(buffer);

    const D3D12_CPU_DESCRIPTOR_HANDLE cpu_handle = Dx12Context.descriptor_manager->allocate_transient_cpu();

    D3D12_CPU_DESCRIPTOR_HANDLE shader_visible_cpu_handle{};
    D3D12_GPU_DESCRIPTOR_HANDLE shader_visible_gpu_handle{};
    Dx12Context.descriptor_manager->allocate_transient_cpu_shader_visible(
        shader_visible_cpu_handle, shader_visible_gpu_handle);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav_desc{};
    uav_desc.Format = DXGI_FORMAT_R32_UINT;
    uav_desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uav_desc.Buffer.FirstElement = offset / sizeof(uint32_t);
    uav_desc.Buffer.NumElements = static_cast<uint32_t>(size / sizeof(uint32_t));
    uav_desc.Buffer.StructureByteStride = 0;
    uav_desc.Buffer.CounterOffsetInBytes = 0;
    uav_desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;

    Dx12Context.device->handle()->CreateUnorderedAccessView(native_buffer.handle(), nullptr, &uav_desc, cpu_handle);
    Dx12Context.device->handle()->CreateUnorderedAccessView(
        native_buffer.handle(), nullptr, &uav_desc, shader_visible_cpu_handle);

    const UINT values[4] = {data, data, data, data};
    m_command_list->ClearUnorderedAccessViewUint(
        shader_visible_gpu_handle, cpu_handle, native_buffer.handle(), values, 0, nullptr);
}

void Dx12CommandBuffer::begin_gpu_marker(std::string_view label)
{
    DX12_DEBUG_BEGIN_GPU_MARKER(m_command_list, label);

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
            m_command_list,
            true);
    }
#endif
}

void Dx12CommandBuffer::end_gpu_marker()
{
#if MIZU_PROFILING_ENABLED
    if (m_tracy_ctx != nullptr)
    {
        MIZU_ASSERT(!m_profiling_zones.empty(), "end_gpu_marker called without a matching begin_gpu_marker");
        m_profiling_zones.pop();
    }
#endif

    DX12_DEBUG_END_GPU_MARKER(m_command_list);
}

} // namespace Mizu::Dx12
