#include "render/render_graph/render_graph_builder.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <queue>
#include <ranges>

#include "base/debug/profiling.h"
#include "render_core/rhi/command_buffer.h"
#include "render_core/rhi/device.h"

#include "render/render_graph/render_graph.h"
#include "render/render_graph/render_graph_resource_registry.h"
#include "render/render_graph/render_graph_transient_memory.h"
#include "render/runtime/renderer.h"
#include "render_graph/render_graph_resource_aliasing.h"

namespace Mizu
{

inline static bool render_graph_is_input_resource_usage(RenderGraphResourceUsageBits usage)
{
    // clang-format off
    return usage == RenderGraphResourceUsageBits::Read 
        || usage == RenderGraphResourceUsageBits::AttachmentRead
        || usage == RenderGraphResourceUsageBits::CopySrc
        || usage == RenderGraphResourceUsageBits::IndirectArgument;
    // clang-format on
}

inline static bool render_graph_is_output_resource_usage(RenderGraphResourceUsageBits usage)
{
    // clang-format off
    return usage == RenderGraphResourceUsageBits::Write 
        || usage == RenderGraphResourceUsageBits::AttachmentWrite
        || usage == RenderGraphResourceUsageBits::CopyDst
        || usage == RenderGraphResourceUsageBits::AccelStructScratch;
    // clang-format on
}

//
// RenderGraphPassResources
//

std::shared_ptr<BufferResource> RenderGraphPassResources::get_buffer(RenderGraphResource resource) const
{
    const auto it = m_buffer_map.find(resource);
    MIZU_ASSERT(it != m_buffer_map.end(), "No buffer with id {} found on RenderGraphPassResources", resource.id);

    return it->second.resource.lock();
}

std::shared_ptr<ImageResource> RenderGraphPassResources::get_image(RenderGraphResource resource) const
{
    const auto it = m_image_map.find(resource);
    MIZU_ASSERT(it != m_image_map.end(), "No image with id {} found on RenderGraphPassResources", resource.id);

    return it->second.resource.lock();
}

std::shared_ptr<AccelerationStructure> RenderGraphPassResources::get_acceleration_structure(
    RenderGraphResource resource) const
{
    const auto it = m_accel_struct_map.find(resource);
    MIZU_ASSERT(
        it != m_accel_struct_map.end(),
        "No acceleration structure with id {} found on RenderGraphPassResources",
        resource.id);

    return it->second.resource.lock();
}

FramebufferAttachment RenderGraphPassResources::get_framebuffer_attachment(
    RenderGraphResource resource,
    LoadOperation load_op,
    StoreOperation store_op,
    glm::vec4 clear_value) const
{
    const auto it = m_image_map.find(resource);
    MIZU_ASSERT(it != m_image_map.end(), "No image with id {} found on RenderGraphPassResources", resource.id);

    const auto image = it->second.resource.lock();
    if (image == nullptr)
        return FramebufferAttachment{};

    MIZU_ASSERT(
        image->get_usage() & ImageUsageBits::Attachment,
        "Trying to get FramebufferAttachment from image that does not have the Attachment usage");

    return FramebufferAttachment{
        .rtv = ImageResourceView::create(image),
        .load_operation = load_op,
        .store_operation = store_op,
        .clear_value = clear_value,
        .read_only = it->second.usage == RenderGraphResourceUsageBits::AttachmentRead,
    };
}

void RenderGraphPassResources::add_resource(
    RenderGraphResource resource,
    std::weak_ptr<BufferResource> buffer,
    RenderGraphResourceUsageBits usage)
{
    BufferResourceUsage buffer_usage{};
    buffer_usage.resource = std::move(buffer);
    buffer_usage.usage = usage;

    m_buffer_map.insert({resource, buffer_usage});
}

void RenderGraphPassResources::add_resource(
    RenderGraphResource resource,
    std::weak_ptr<ImageResource> image,
    RenderGraphResourceUsageBits usage)
{
    ImageResourceUsage image_usage{};
    image_usage.resource = std::move(image);
    image_usage.usage = usage;

    m_image_map.insert({resource, image_usage});
}

void RenderGraphPassResources::add_resource(
    RenderGraphResource resource,
    std::weak_ptr<AccelerationStructure> accel_struct,
    RenderGraphResourceUsageBits usage)
{
    AccelerationStructureResourceUsage accel_struct_usage{};
    accel_struct_usage.resource = std::move(accel_struct);
    accel_struct_usage.usage = usage;

    m_accel_struct_map.insert({resource, accel_struct_usage});
}

//
// RenderGraphPassBuilder
//

RenderGraphPassBuilder::RenderGraphPassBuilder(RenderGraphBuilder& builder, std::string_view name, size_t pass_idx)
    : m_builder(builder)
    , m_hint(RenderGraphPassHint::Raster)
    , m_name(name)
    , m_pass_idx(pass_idx)
    , m_has_outputs(false)
{
}

void RenderGraphPassBuilder::set_hint(RenderGraphPassHint hint)
{
    m_hint = hint;

    if (!m_builder.m_config.async_compute_enabled && m_hint == RenderGraphPassHint::AsyncCompute)
    {
        MIZU_LOG_WARNING(
            "Trying to use AsyncCompute in pass '{}' when it is not enabled/supported, falling back to Compute",
            m_name);

        m_hint = RenderGraphPassHint::Compute;
    }
}

RenderGraphResource RenderGraphPassBuilder::read(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::Read);
}

RenderGraphResource RenderGraphPassBuilder::write(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::Write);
}

RenderGraphResource RenderGraphPassBuilder::attachment_read(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::AttachmentRead);
}

RenderGraphResource RenderGraphPassBuilder::attachment_write(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::AttachmentWrite);
}

RenderGraphResource RenderGraphPassBuilder::copy_src(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::CopySrc);
}

RenderGraphResource RenderGraphPassBuilder::copy_dst(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::CopyDst);
}

RenderGraphResource RenderGraphPassBuilder::accel_struct_scratch(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::AccelStructScratch);
}

RenderGraphResource RenderGraphPassBuilder::indirect_argument(RenderGraphResource resource)
{
    return add_resource_access(resource, RenderGraphResourceUsageBits::IndirectArgument);
}

FramebufferInfo RenderGraphPassBuilder::get_framebuffer_info() const
{
    FramebufferInfo info{};

    for (const RenderGraphAccessRecord& access : m_accesses)
    {
        const bool is_attachment = (access.usage & RenderGraphResourceUsageBits::AttachmentWrite) != 0
                                   || (access.usage & RenderGraphResourceUsageBits::AttachmentRead) != 0;
        if (!is_attachment)
            continue;

        const ImageFormat format = m_builder.get_image_desc(access.resource).format;

        if (is_depth_format(format))
        {
            MIZU_ASSERT(
                !info.depth_stencil_attachment.has_value(),
                "Pass '{}' registers more than one depth stencil attachment",
                m_name);
            info.depth_stencil_attachment = format;
        }
        else
        {
            info.color_attachments.push_back(format);
        }
    }

    return info;
}

std::span<const RenderGraphAccessRecord> RenderGraphPassBuilder::get_access_records() const
{
    return m_accesses;
}

RenderGraphResource RenderGraphPassBuilder::add_resource_access(
    RenderGraphResource resource,
    RenderGraphResourceUsageBits usage)
{
#if MIZU_DEBUG
    for (const RenderGraphAccessRecord& existing : m_accesses)
    {
        if (existing.resource == resource)
        {
            const bool existing_is_input = render_graph_is_input_resource_usage(existing.usage);
            const bool existing_is_output = render_graph_is_output_resource_usage(existing.usage);
            const bool new_is_input = render_graph_is_input_resource_usage(usage);
            const bool new_is_output = render_graph_is_output_resource_usage(usage);

            MIZU_ASSERT(
                !(existing_is_input && new_is_output) && !(existing_is_output && new_is_input),
                "Pass '{}' cannot both read and write resource id {} in the same pass",
                m_name,
                resource.id);
        }
    }
#endif

    RenderGraphAccessRecord& record = m_accesses.emplace_back();
    record.resource = resource;
    record.usage = usage;
    record.pass_idx = m_pass_idx;

    RenderGraphResourceDescription& desc = m_builder.get_resource_desc(resource);
    desc.usage |= usage;

    populate_dependency_info(record, desc);

    desc.first_pass_idx = std::min(desc.first_pass_idx, m_pass_idx);
    desc.last_pass_idx = std::max(desc.last_pass_idx, m_pass_idx);

    m_has_outputs |= render_graph_is_output_resource_usage(usage);

    return resource;
}

template <typename T, typename V>
static void add_unique(T& vec, V value)
{
    for (const auto v : vec)
    {
        if (v == value)
            return;
    }

    vec.push_back(value);
}

void RenderGraphPassBuilder::populate_dependency_info(
    RenderGraphAccessRecord& record,
    RenderGraphResourceDescription& desc)
{
    const bool is_input = render_graph_is_input_resource_usage(record.usage);
    const bool is_output = render_graph_is_output_resource_usage(record.usage);

    std::vector<size_t> frontier_passes{};

    if (desc.last_write_pass != INVALID_PASS_IDX)
    {
        frontier_passes.push_back(desc.last_write_pass);
    }

    std::vector<RenderGraphPendingRead>& pending_reads = m_builder.m_pending_reads;

    if (is_output)
    {
        for (size_t read_idx = desc.pending_reads_head; read_idx != INVALID_PENDING_READ_IDX;
             read_idx = pending_reads[read_idx].next)
        {
            add_unique(frontier_passes, pending_reads[read_idx].pass_idx);
        }
    }

    for (size_t prev_pass_idx : frontier_passes)
    {
        if (prev_pass_idx == m_pass_idx)
            continue;

        RenderGraphPassBuilder& prev_builder = m_builder.m_passes[prev_pass_idx];
        add_unique(prev_builder.m_pass_outputs, m_pass_idx);
        add_unique(m_pass_inputs, prev_pass_idx);
    }

    if (is_output)
    {
        desc.last_write_pass = m_pass_idx;
        desc.pending_reads_head = INVALID_PENDING_READ_IDX;
        desc.pending_reads_tail = INVALID_PENDING_READ_IDX;
    }
    else if (is_input)
    {
        for (size_t read_idx = desc.pending_reads_head; read_idx != INVALID_PENDING_READ_IDX;
             read_idx = pending_reads[read_idx].next)
        {
            if (pending_reads[read_idx].pass_idx == m_pass_idx)
                return;
        }

        const size_t new_read_idx = pending_reads.size();
        pending_reads.push_back({.pass_idx = m_pass_idx, .next = INVALID_PENDING_READ_IDX});

        if (desc.pending_reads_tail == INVALID_PENDING_READ_IDX)
            desc.pending_reads_head = new_read_idx;
        else
            pending_reads[desc.pending_reads_tail].next = new_read_idx;

        desc.pending_reads_tail = new_read_idx;
    }
}

//
// RenderGraphBuilder
//

RenderGraphBuilder::RenderGraphBuilder(RenderGraphBuilderConfig config) : m_config(std::move(config))
{
    constexpr size_t PASSES_TO_RESERVE = 120;
    m_passes.reserve(PASSES_TO_RESERVE);
}

void RenderGraphBuilder::reset()
{
    MIZU_PROFILE_SCOPED;

    m_resources.clear();
    m_external_resources.clear();
    m_passes.clear();
    m_pending_reads.clear();
    m_access_links.clear();
}

RenderGraphResource RenderGraphBuilder::create_buffer(BufferDescription desc)
{
    RenderGraphResource resource_ref{};
    resource_ref.id = m_resources.size();

    RenderGraphResourceDescription& resource_desc = m_resources.emplace_back();
    resource_desc.resource = resource_ref;
    resource_desc.type = RenderGraphResourceType::Buffer;
    resource_desc.usage = RenderGraphResourceUsageBits::None;
    resource_desc.concurrent_usage = false;
    resource_desc.desc = std::move(desc);

    return resource_ref;
}

RenderGraphResource RenderGraphBuilder::create_constant_buffer(uint64_t size, std::string name)
{
    BufferDescription desc{};
    desc.size = size;
    desc.stride = 0;
    desc.usage = BufferUsageBits::ConstantBuffer;
    desc.name = std::move(name);

    return create_buffer(desc);
}

RenderGraphResource RenderGraphBuilder::create_structured_buffer(uint64_t size, uint64_t stride, std::string name)
{
    BufferDescription desc{};
    desc.size = size;
    desc.stride = static_cast<uint32_t>(stride);
    desc.usage = BufferUsageBits::None;
    desc.name = std::move(name);

    return create_buffer(desc);
}

RenderGraphResource RenderGraphBuilder::create_texture(ImageDescription desc)
{
    RenderGraphResource resource_ref{};
    resource_ref.id = m_resources.size();

    RenderGraphResourceDescription& resource_desc = m_resources.emplace_back();
    resource_desc.resource = resource_ref;
    resource_desc.type = RenderGraphResourceType::Texture;
    resource_desc.usage = RenderGraphResourceUsageBits::None;
    resource_desc.concurrent_usage = false;
    resource_desc.desc = std::move(desc);

    return resource_ref;
}

RenderGraphResource RenderGraphBuilder::create_texture2d(
    uint32_t width,
    uint32_t height,
    ImageFormat format,
    std::string name)
{
    ImageDescription desc{};
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.type = ImageType::Image2D;
    desc.format = format;
    desc.usage = ImageUsageBits::None;
    desc.name = std::move(name);

    return create_texture(desc);
}

RenderGraphResource RenderGraphBuilder::register_external_buffer(
    std::shared_ptr<BufferResource> buffer,
    RenderGraphExternalBufferState state)
{
    RenderGraphResource resource_ref{};
    resource_ref.id = m_resources.size();

    RenderGraphResourceDescription& resource_desc = m_resources.emplace_back();
    resource_desc.resource = resource_ref;
    resource_desc.type = RenderGraphResourceType::Buffer;
    resource_desc.external_index = m_external_resources.size();

    RenderGraphExternalResourceDescription& external_resource_desc = m_external_resources.emplace_back();
    external_resource_desc.value = std::move(buffer);
    external_resource_desc.state = std::move(state);

    return resource_ref;
}

RenderGraphResource RenderGraphBuilder::register_external_texture(
    std::shared_ptr<ImageResource> image,
    RenderGraphExternalImageState state)
{
    RenderGraphResource resource_ref{};
    resource_ref.id = m_resources.size();

    RenderGraphResourceDescription& resource_desc = m_resources.emplace_back();
    resource_desc.resource = resource_ref;
    resource_desc.type = RenderGraphResourceType::Texture;
    resource_desc.external_index = m_external_resources.size();

    RenderGraphExternalResourceDescription& external_resource_desc = m_external_resources.emplace_back();
    external_resource_desc.value = std::move(image);
    external_resource_desc.state = std::move(state);

    return resource_ref;
}

RenderGraphResource RenderGraphBuilder::register_external_acceleration_structure(
    std::shared_ptr<AccelerationStructure> acceleration_structure,
    RenderGraphExternalAccelStructState state)
{
    RenderGraphResource resource_ref{};
    resource_ref.id = m_resources.size();

    RenderGraphResourceDescription& resource_desc = m_resources.emplace_back();
    resource_desc.resource = resource_ref;
    resource_desc.type = RenderGraphResourceType::AccelerationStructure;
    resource_desc.external_index = m_external_resources.size();

    RenderGraphExternalResourceDescription& external_resource_desc = m_external_resources.emplace_back();
    external_resource_desc.value = std::move(acceleration_structure);
    external_resource_desc.state = std::move(state);

    return resource_ref;
}

const BufferDescription& RenderGraphBuilder::get_buffer_desc(RenderGraphResource resource) const
{
    const RenderGraphResourceDescription& desc = get_resource_desc(resource);
    MIZU_ASSERT(
        desc.type == RenderGraphResourceType::Buffer,
        "Trying to get BufferDescription from resource that is not a buffer");

    if (desc.is_external())
    {
        const BufferResource& buffer = *get_external_resource_desc(resource).buffer();
        return buffer.get_description();
    }

    return std::get<BufferDescription>(desc.desc);
}

void RenderGraphBuilder::set_deferred_buffer_size(RenderGraphResource resource, uint64_t size)
{
    // TODO: Not the biggest fan of this. This is for resources that need to be created early on the RenderGraphBuilder
    // frame because the pass that uses them needs to run early, but their size is not well know until later.

    RenderGraphResourceDescription& desc = get_resource_desc(resource);
    MIZU_ASSERT(
        desc.type == RenderGraphResourceType::Buffer, "Trying to set the size of a resource that is not a buffer");
    MIZU_ASSERT(!desc.is_external(), "Can't set the size of an external buffer");

    BufferDescription& buffer_desc = std::get<BufferDescription>(desc.desc);

    uint64_t quantized = buffer_desc.stride > 0 ? buffer_desc.stride : 1;
    while (quantized < size)
    {
        quantized *= 2;
    }

    buffer_desc.size = quantized;
}

const ImageDescription& RenderGraphBuilder::get_image_desc(RenderGraphResource resource) const
{
    const RenderGraphResourceDescription& desc = get_resource_desc(resource);
    MIZU_ASSERT(
        desc.type == RenderGraphResourceType::Texture,
        "Trying to get ImageDescription from resource that is not a texture");

    if (desc.is_external())
    {
        const ImageResource& image = *get_external_resource_desc(resource).image();
        return image.get_description();
    }

    return std::get<ImageDescription>(desc.desc);
}

void RenderGraphBuilder::compile(RenderGraph& graph, const RenderGraphBuilderCompileOptions& options)
{
    MIZU_PROFILE_SCOPED;

    graph.reset();

    MIZU_ASSERT(!m_passes.empty(), "Can't compile RenderGraph without passes");

    const DeviceProperties& device_props = g_render_device->get_properties();

    // Only use async compute if the device supports it
    m_config.async_compute_enabled = m_config.async_compute_enabled && device_props.async_compute;

    RenderGraphTransientMemory& transient_memory = options.transient_memory;
    RenderGraphResourceRegistry& resource_registry = options.resource_registry;

    //
    // Graph analysis
    //

    const auto topology_sort_cmp = [&](size_t a, size_t b) -> bool {
        const RenderGraphPassBuilder& pass_a = m_passes[a];
        const RenderGraphPassBuilder& pass_b = m_passes[b];

        if (pass_a.m_hint != pass_b.m_hint && m_config.async_compute_enabled)
        {
            const bool a_is_async_compute = pass_a.m_hint == RenderGraphPassHint::AsyncCompute;
            const bool b_is_async_compute = pass_b.m_hint == RenderGraphPassHint::AsyncCompute;

            if (a_is_async_compute || b_is_async_compute)
            {
                // If b is async, b is the higher priority so return true  == 'a has lower priority'.
                // If a is async, a is the higher priority so return false == 'a has higher priority'.
                // If both are async, the order doesn't matter that much.
                return b_is_async_compute;
            }
        }

        return pass_a.m_pass_idx > pass_b.m_pass_idx;
    };

    const auto pass_hint_to_command_buffer_type = [&](RenderGraphPassHint hint) {
        switch (hint)
        {
        case RenderGraphPassHint::Raster:
        case RenderGraphPassHint::Compute:
        case RenderGraphPassHint::RayTracing:
        case RenderGraphPassHint::Transfer:
            return CommandBufferType::Graphics;
        case RenderGraphPassHint::AsyncCompute:
            return m_config.async_compute_enabled ? CommandBufferType::Compute : CommandBufferType::Graphics;
        }
    };

    constexpr size_t BITSET_SIZE = 64; // uint64_t
    const size_t words = (m_passes.size() + BITSET_SIZE - 1) / BITSET_SIZE;

    const auto set_bit = [&](std::vector<uint64_t>& bits, size_t i) {
        bits[i / BITSET_SIZE] |= (1ULL << (i % BITSET_SIZE));
    };

    const auto test_bit = [&](const std::vector<uint64_t>& bits, size_t i) -> bool {
        return (bits[i / BITSET_SIZE] >> (i % BITSET_SIZE)) & 1;
    };

    const auto union_bits = [&](std::vector<uint64_t>& dst, const std::vector<uint64_t>& src) {
        for (size_t w = 0; w < words; ++w)
            dst[w] |= src[w];
    };

    const auto add_unique = [](inplace_vector<size_t, RENDER_GRAPH_MAX_PASS_DEPENDENCIES>& vec, size_t value) {
        for (size_t v : vec)
        {
            if (v == value)
                return;
        }
        vec.push_back(value);
    };

    // Topologically sort graph

    MIZU_PROFILE_ZONE_BEGIN_NAME(topological_sort_ctx, "Topological Sort");

    std::vector<uint32_t> in_degree(m_passes.size(), 0);
    std::vector<bool> has_cross_queue_dep(m_passes.size(), false);
    std::vector<bool> has_cross_queue_out(m_passes.size(), false);

    for (const RenderGraphPassBuilder& pass_info : m_passes)
    {
        const CommandBufferType pass_type = pass_hint_to_command_buffer_type(pass_info.m_hint);

        for (size_t output_idx : pass_info.m_pass_outputs)
        {
            in_degree[output_idx] += 1;

            // Check if the output has a cross queue dependencies
            const CommandBufferType output_type = pass_hint_to_command_buffer_type(m_passes[output_idx].m_hint);

            if (output_type != pass_type)
            {
                has_cross_queue_dep[output_idx] = true;
                has_cross_queue_out[pass_info.m_pass_idx] = true;
            }
        }
    }

    std::priority_queue<size_t, std::vector<size_t>, decltype(topology_sort_cmp)> priority_queue(topology_sort_cmp);
    for (size_t i = 0; i < m_passes.size(); ++i)
    {
        if (in_degree[i] == 0)
            priority_queue.push(i);
    }

    std::vector<size_t> sorted_topology;
    sorted_topology.reserve(m_passes.size());

    while (!priority_queue.empty())
    {
        const size_t top = priority_queue.top();
        priority_queue.pop();

        sorted_topology.push_back(top);

        for (size_t adj : m_passes[top].m_pass_outputs)
        {
            if (--in_degree[adj] == 0)
            {
                priority_queue.push(adj);
            }
        }
    }

    MIZU_ASSERT(sorted_topology.size() == m_passes.size(), "A cycle was detected in the RenderGraph");

    MIZU_PROFILE_ZONE_END(topological_sort_ctx);

    // Transitive reduction

    MIZU_PROFILE_ZONE_BEGIN_NAME(transitive_reduction_ctx, "Transitive Reduction");

    std::vector<std::vector<uint64_t>> reachable_vec(sorted_topology.size(), std::vector<uint64_t>(words, 0));

    for (size_t pass_idx : sorted_topology | std::views::reverse)
    {
        const RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

        for (size_t output_idx : pass_info.m_pass_outputs)
        {
            set_bit(reachable_vec[pass_idx], output_idx);
            union_bits(reachable_vec[pass_idx], reachable_vec[output_idx]);
        }
    }

    for (size_t pass_idx : sorted_topology)
    {
        RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

        pass_info.m_pass_outputs.erase(
            std::remove_if(
                pass_info.m_pass_outputs.begin(),
                pass_info.m_pass_outputs.end(),
                [&](size_t output_idx) -> bool {
                    for (size_t adj_idx : pass_info.m_pass_outputs)
                    {
                        if (output_idx != adj_idx && test_bit(reachable_vec[adj_idx], output_idx))
                        {
                            // Also remove the corresponding input from the output pass
                            auto& inputs = m_passes[output_idx].m_pass_inputs;
                            inputs.erase(std::remove(inputs.begin(), inputs.end(), pass_idx), inputs.end());

                            return true;
                        }
                    }
                    return false;
                }),
            pass_info.m_pass_outputs.end());
    }

    MIZU_PROFILE_ZONE_END(transitive_reduction_ctx);

    // Merge passes

    MIZU_PROFILE_ZONE_BEGIN_NAME(merge_passes_ctx, "Merge Passes");

    std::vector<CommandBufferBatch>& batches = graph.m_command_buffer_batches;
    batches.reserve(m_passes.size());

    std::vector<size_t> pass_to_batch(m_passes.size(), INVALID_PASS_IDX);

    constexpr size_t INVALID_BATCH_IDX = std::numeric_limits<size_t>::max();
    std::array<size_t, meta::enum_count_v<CommandBufferType>> last_unsealed = {
        INVALID_BATCH_IDX, INVALID_BATCH_IDX, INVALID_BATCH_IDX};
    std::array<size_t, meta::enum_count_v<CommandBufferType>> last_sealed = {
        INVALID_BATCH_IDX, INVALID_BATCH_IDX, INVALID_BATCH_IDX};

    for (size_t pass_idx : sorted_topology)
    {
        const RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

        const CommandBufferType pass_queue_type = pass_hint_to_command_buffer_type(pass_info.m_hint);
        const size_t pass_queue_type_idx = static_cast<size_t>(pass_queue_type);

        size_t target_batch_idx = last_unsealed[pass_queue_type_idx];

        if (target_batch_idx != INVALID_BATCH_IDX && !has_cross_queue_dep[pass_idx])
        {
            batches[target_batch_idx].pass_indices.push_back(pass_idx);
        }
        else
        {
            if (target_batch_idx != INVALID_BATCH_IDX)
            {
                batches[target_batch_idx].sealed = true;
                last_sealed[pass_queue_type_idx] = target_batch_idx;
            }

            const size_t new_idx = batches.size();

            CommandBufferBatch& new_batch = batches.emplace_back();
            new_batch.idx = new_idx;
            new_batch.type = pass_queue_type;
            new_batch.pass_indices.push_back(pass_idx);

            last_unsealed[pass_queue_type_idx] = new_idx;
            target_batch_idx = new_idx;
        }

        pass_to_batch[pass_idx] = target_batch_idx;

        // Build batch dependencies using precomputed inputs
        for (size_t input_pass_idx : pass_info.m_pass_inputs)
        {
            const size_t input_batch_idx = pass_to_batch[input_pass_idx];
            if (input_batch_idx != target_batch_idx)
            {
                add_unique(batches[target_batch_idx].incoming_batch_indices, input_batch_idx);
                add_unique(batches[input_batch_idx].outgoing_batch_indices, target_batch_idx);
            }
        }

        // Add inherent dependency between batches of the same type
        if (last_sealed[pass_queue_type_idx] != INVALID_BATCH_IDX)
        {
            const size_t last_sealed_idx = last_sealed[pass_queue_type_idx];
            if (last_sealed_idx != target_batch_idx)
            {
                add_unique(batches[target_batch_idx].incoming_batch_indices, last_sealed_idx);
                add_unique(batches[last_sealed_idx].outgoing_batch_indices, target_batch_idx);
            }
        }

        if (has_cross_queue_out[pass_idx])
        {
            batches[target_batch_idx].sealed = true;
            last_unsealed[pass_queue_type_idx] = INVALID_BATCH_IDX;
            last_sealed[pass_queue_type_idx] = target_batch_idx;
        }
    }

    MIZU_PROFILE_ZONE_END(merge_passes_ctx);

    // Resource sharing info

    MIZU_PROFILE_ZONE_BEGIN_NAME(resource_sharing_ctx, "Resource Sharing");

    const size_t batch_words = (batches.size() + BITSET_SIZE - 1) / BITSET_SIZE;
    std::vector<std::vector<uint64_t>> batch_reachable(batches.size(), std::vector<uint64_t>(batch_words, 0));

    for (size_t batch_idx = batches.size(); batch_idx-- > 0;)
    {
        for (size_t out_batch : batches[batch_idx].outgoing_batch_indices)
        {
            set_bit(batch_reachable[batch_idx], out_batch);
            union_bits(batch_reachable[batch_idx], batch_reachable[out_batch]);
        }
    }

    std::vector<std::vector<size_t>> resource_batches(m_resources.size());

    for (size_t pass_idx = 0; pass_idx < m_passes.size(); ++pass_idx)
    {
        const RenderGraphPassBuilder& pass_info = m_passes[pass_idx];
        const size_t batch_idx = pass_to_batch[pass_idx];

        for (const RenderGraphAccessRecord& access : pass_info.m_accesses)
        {
            std::vector<size_t>& batches_vec = resource_batches[access.resource.id];

            bool already_present = false;
            for (size_t b : batches_vec)
            {
                if (b == batch_idx)
                {
                    already_present = true;
                    break;
                }
            }

            if (!already_present)
            {
                batches_vec.push_back(batch_idx);
            }
        }
    }

    for (size_t res_idx = 0; res_idx < m_resources.size(); ++res_idx)
    {
        RenderGraphResourceDescription& desc = m_resources[res_idx];
        const std::vector<size_t>& using_batches = resource_batches[res_idx];

        for (size_t batch_idx : using_batches)
        {
            desc.used_queue_types.set(batches[batch_idx].type);
        }

        if (desc.used_queue_types.count() <= 1)
            continue;

        for (size_t i = 0; i < using_batches.size() && !desc.concurrent_usage; ++i)
        {
            for (size_t j = i + 1; j < using_batches.size() && !desc.concurrent_usage; ++j)
            {
                const size_t b1 = using_batches[i];
                const size_t b2 = using_batches[j];

                if (batches[b1].type != batches[b2].type)
                {
                    // if !reachable(b1 -> b2) and !reachable(b2 - >b1) it means that there is not dependency/path
                    // between the two (b1 -> b2, b2 -> b1), therefore they can run concurrently.
                    if (!test_bit(batch_reachable[b1], b2) && !test_bit(batch_reachable[b2], b1))
                    {
                        desc.concurrent_usage = true;
                    }
                }
            }
        }
    }

    MIZU_PROFILE_ZONE_END(resource_sharing_ctx);

    // Calculate resource dependencies

    MIZU_PROFILE_ZONE_BEGIN_NAME(resource_dependencies_ctx, "Resource dependencies");

    using Link = RenderGraphAccessRecord::Link;

    static constexpr size_t INVALID_FRONTIER_READ_IDX = std::numeric_limits<size_t>::max();

    struct FrontierRead
    {
        Link link{};
        size_t next = INVALID_FRONTIER_READ_IDX;
    };

    struct ResourceFrontier
    {
        Link last_write{};
        size_t reads_head = INVALID_FRONTIER_READ_IDX;
        size_t reads_tail = INVALID_FRONTIER_READ_IDX;
    };

    std::vector<ResourceFrontier> frontiers(m_resources.size());
    std::vector<FrontierRead> frontier_reads{};

    std::vector<Link> prevs{};
    std::vector<Link> candidates{};

    m_access_links.clear();

    for (size_t pass_idx : sorted_topology)
    {
        RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

        for (size_t access_idx = 0; access_idx < pass_info.m_accesses.size(); ++access_idx)
        {
            RenderGraphAccessRecord& record = pass_info.m_accesses[access_idx];
            ResourceFrontier& frontier = frontiers[record.resource.id];

            const bool is_output = render_graph_is_output_resource_usage(record.usage);

            prevs.clear();
            if (frontier.last_write.is_valid())
            {
                prevs.push_back(frontier.last_write);
            }

            for (size_t read_idx = frontier.reads_head; read_idx != INVALID_FRONTIER_READ_IDX;
                 read_idx = frontier_reads[read_idx].next)
            {
                const Link r = frontier_reads[read_idx].link;
                if (is_output || test_bit(reachable_vec[r.pass_idx], pass_idx))
                {
                    prevs.push_back(r);
                }
            }

            candidates = prevs;
            prevs.erase(
                std::remove_if(
                    prevs.begin(),
                    prevs.end(),
                    [&](const Link& candidate) {
                        for (const Link& other : candidates)
                        {
                            const bool is_same =
                                candidate.pass_idx == other.pass_idx && candidate.access_idx == other.access_idx;
                            if (!is_same && test_bit(reachable_vec[candidate.pass_idx], other.pass_idx))
                                return true;
                        }
                        return false;
                    }),
                prevs.end());

            record.prevs_offset = m_access_links.size();
            record.prevs_count = prevs.size();
            record.nexts_count = 0;

            for (const Link& p : prevs)
            {
                m_access_links.push_back(p);

                RenderGraphAccessRecord& prev_record = get_access_record(p);
                prev_record.nexts_count += 1;
            }

            if (is_output)
            {
                frontier.last_write = {pass_idx, access_idx};
                frontier.reads_head = INVALID_FRONTIER_READ_IDX;
                frontier.reads_tail = INVALID_FRONTIER_READ_IDX;
            }
            else
            {
                const size_t new_read_idx = frontier_reads.size();
                frontier_reads.push_back({.link = {pass_idx, access_idx}, .next = INVALID_FRONTIER_READ_IDX});

                if (frontier.reads_tail == INVALID_FRONTIER_READ_IDX)
                    frontier.reads_head = new_read_idx;
                else
                    frontier_reads[frontier.reads_tail].next = new_read_idx;

                frontier.reads_tail = new_read_idx;
            }
        }
    }

    size_t nexts_offset = m_access_links.size();
    for (size_t pass_idx : sorted_topology)
    {
        for (RenderGraphAccessRecord& record : m_passes[pass_idx].m_accesses)
        {
            record.nexts_offset = nexts_offset;
            nexts_offset += record.nexts_count;
            record.nexts_count = 0;
        }
    }

    m_access_links.resize(nexts_offset);

    for (size_t pass_idx : sorted_topology)
    {
        const RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

        for (size_t access_idx = 0; access_idx < pass_info.m_accesses.size(); ++access_idx)
        {
            const RenderGraphAccessRecord& record = pass_info.m_accesses[access_idx];

            for (size_t i = 0; i < record.prevs_count; ++i)
            {
                RenderGraphAccessRecord& prev_record = get_access_record(m_access_links[record.prevs_offset + i]);
                m_access_links[prev_record.nexts_offset + prev_record.nexts_count] = {pass_idx, access_idx};
                prev_record.nexts_count += 1;
            }
        }
    }

    MIZU_PROFILE_ZONE_END(resource_dependencies_ctx);

    //
    // Create resources
    //

    MIZU_PROFILE_ZONE_BEGIN_NAME(create_resources_ctx, "Create Resources");

    std::unordered_map<RenderGraphResource, std::shared_ptr<BufferResource>> buffer_resources_map;
    buffer_resources_map.reserve(m_resources.size());
    std::unordered_map<RenderGraphResource, std::shared_ptr<ImageResource>> image_resources_map;
    image_resources_map.reserve(m_resources.size());
    std::unordered_map<RenderGraphResource, std::shared_ptr<AccelerationStructure>>
        acceleration_structure_resources_map;
    acceleration_structure_resources_map.reserve(m_resources.size());

    std::vector<AliasingResource> aliasing_resources;
    aliasing_resources.reserve(m_resources.size());

    MemoryRequirements transient_reqs{};
    transient_reqs.memory_type_bits = std::numeric_limits<uint32_t>::max();

    for (RenderGraphResourceDescription& resource_desc : m_resources)
    {
        if (resource_desc.usage == RenderGraphResourceUsageBits::None)
        {
            MIZU_LOG_WARNING(
                "Resource with id {} and name {} does not have any usages, ignoring",
                resource_desc.resource.id,
                std::visit([&](const auto& value) -> std::string_view { return value.name; }, resource_desc.desc));
            continue;
        }

        if (resource_desc.is_external())
        {
            switch (resource_desc.type)
            {
            case RenderGraphResourceType::Buffer: {
                const RenderGraphExternalResourceDescription& external_desc =
                    get_external_resource_desc(resource_desc.resource);
                buffer_resources_map.insert({resource_desc.resource, external_desc.buffer()});
                break;
            }
            case RenderGraphResourceType::Texture: {
                const RenderGraphExternalResourceDescription& external_desc =
                    get_external_resource_desc(resource_desc.resource);
                image_resources_map.insert({resource_desc.resource, external_desc.image()});
                break;
            }
            case RenderGraphResourceType::AccelerationStructure: {
                const RenderGraphExternalResourceDescription& external_desc =
                    get_external_resource_desc(resource_desc.resource);
                acceleration_structure_resources_map.insert(
                    {resource_desc.resource, external_desc.acceleration_structure()});
                break;
            }
            }

            continue;
        }

        MemoryRequirements memory_reqs{};

        switch (resource_desc.type)
        {
        case RenderGraphResourceType::Buffer: {
            BufferDescription& desc = resource_desc.buffer();
            desc.usage |= get_buffer_usage_bits(resource_desc.usage);

            if (resource_desc.concurrent_usage)
            {
                desc.sharing_mode = ResourceSharingMode::Concurrent;
                desc.queue_families = resource_desc.used_queue_types;
            }

            memory_reqs = g_render_device->get_buffer_memory_requirements(desc);

            break;
        }
        case RenderGraphResourceType::Texture: {
            ImageDescription& desc = resource_desc.image();
            desc.usage |= get_image_usage_bits(resource_desc.usage);

            if (resource_desc.concurrent_usage)
            {
                desc.sharing_mode = ResourceSharingMode::Concurrent;
                desc.queue_families = resource_desc.used_queue_types;
            }

            memory_reqs = g_render_device->get_image_memory_requirements(desc);

            break;
        }
        case RenderGraphResourceType::AccelerationStructure: {
            MIZU_UNREACHABLE("Not implemented");
            continue;
            break;
        }
        }

        transient_reqs.memory_type_bits &= memory_reqs.memory_type_bits;

        AliasingResource aliasing_resource{};
        aliasing_resource.resource = resource_desc.resource;
        aliasing_resource.begin = resource_desc.first_pass_idx;
        aliasing_resource.end = resource_desc.last_pass_idx;
        aliasing_resource.size = memory_reqs.size;
        aliasing_resource.alignment = memory_reqs.alignment;

        aliasing_resources.push_back(aliasing_resource);
    }

    uint64_t total_size = 0;
    render_graph_alias_resources(aliasing_resources, total_size);

    const std::optional<MemoryTypeId> memory_type =
        g_render_device->find_memory_type(transient_reqs, HeapDomain::DeviceLocal);
    MIZU_ASSERT(memory_type.has_value(), "Transient resources don't share a compatible memory type");

    if (transient_memory.needs_recreate(*memory_type, total_size))
    {
        transient_memory.recreate(*memory_type, total_size);
    }

    const std::shared_ptr<GpuHeap>& heap = transient_memory.get_heap();

    for (const AliasingResource& resource : aliasing_resources)
    {
        const RenderGraphResourceDescription& resource_desc = get_resource_desc(resource.resource);
        switch (resource_desc.type)
        {
        case RenderGraphResourceType::Buffer: {
            const auto buffer = resource_registry.create_buffer(resource_desc.buffer(), heap, resource.offset);
            buffer_resources_map.insert({resource_desc.resource, buffer});
            break;
        }
        case RenderGraphResourceType::Texture: {
            const auto image = resource_registry.create_image(resource_desc.image(), heap, resource.offset);
            image_resources_map.insert({resource_desc.resource, image});
            break;
        }
        case RenderGraphResourceType::AccelerationStructure: {
            MIZU_UNREACHABLE("Not implemented");
            break;
        }
        }
    }

    resource_registry.purge();

    MIZU_PROFILE_ZONE_END(create_resources_ctx);

    //
    // Create passes
    //

    MIZU_PROFILE_ZONE_BEGIN_NAME(create_passes_ctx, "Create Passes");

    for (CommandBufferBatch& batch : batches)
    {
        batch.command_buffer = g_render_device->create_command_buffer(batch.type);

        for (size_t pass_idx : batch.pass_indices)
        {
            const RenderGraphPassBuilder& pass_info = m_passes[pass_idx];

            if (!validate_render_pass_builder(pass_info))
            {
                continue;
            }

            const size_t pass_resources_idx = graph.m_pass_resources.size();
            RenderGraphPassResources& pass_resources = graph.m_pass_resources.emplace_back();

            const auto push_transition = [](ResourceTransitionBatchCmd& transition_batch, const auto& transition_cmd) {
                if (transition_cmd.has_value())
                    transition_batch.transitions.push_back(*transition_cmd);
            };

            // Add resource transitions
            ResourceTransitionBatchCmd acquire_transition_batch{};

            for (const RenderGraphAccessRecord& access : pass_info.get_access_records())
            {
                const RenderGraphResourceDescription& resource_desc = get_resource_desc(access.resource);

                switch (resource_desc.type)
                {
                case RenderGraphResourceType::Buffer: {
                    const auto& buffer = buffer_resources_map.at(resource_desc.resource);
                    pass_resources.add_resource(resource_desc.resource, buffer, access.usage);

                    const BufferResource& buffer_resource = *pass_resources.get_buffer(resource_desc.resource);
                    const std::optional<BufferTransitionCmd> acquire_cmd =
                        get_buffer_acquire_transition(batch, buffer_resource, access, batches, pass_to_batch);

                    push_transition(acquire_transition_batch, acquire_cmd);

                    break;
                }
                case RenderGraphResourceType::Texture: {
                    const auto& image = image_resources_map.at(resource_desc.resource);
                    pass_resources.add_resource(resource_desc.resource, image, access.usage);

                    const ImageResource& image_resource = *pass_resources.get_image(resource_desc.resource);
                    const std::optional<ImageTransitionCmd> acquire_cmd =
                        get_image_acquire_transition(batch, image_resource, access, batches, pass_to_batch);

                    push_transition(acquire_transition_batch, acquire_cmd);

                    break;
                }
                case RenderGraphResourceType::AccelerationStructure: {
                    const auto& accel_struct = acceleration_structure_resources_map.at(resource_desc.resource);
                    pass_resources.add_resource(resource_desc.resource, accel_struct, access.usage);

                    // TODO: Investigate if transitions are needed for Acceleration Structures
                    const AccelerationStructure& accel_struct_resource =
                        *pass_resources.get_acceleration_structure(resource_desc.resource);
                    const std::optional<AccelStructTransitionCmd> acquire_cmd = get_accel_struct_acquire_transition(
                        batch, accel_struct_resource, access, batches, pass_to_batch);

                    push_transition(acquire_transition_batch, acquire_cmd);

                    break;
                }
                }
            }

            if (!acquire_transition_batch.transitions.empty())
                batch.commands.push_back(acquire_transition_batch);

            // Add pass execution function
            const PassExecuteCmd cmd{pass_info.m_name, std::move(pass_info.m_execute_func), pass_resources_idx};
            batch.commands.push_back(cmd);

            // Check if any release barriers or external resource transitions are needed and add them
            ResourceTransitionBatchCmd release_transition_batch{};

            for (const RenderGraphAccessRecord& access : pass_info.get_access_records())
            {
                const RenderGraphResourceDescription& resource_desc = get_resource_desc(access.resource);

                switch (resource_desc.type)
                {
                case RenderGraphResourceType::Buffer: {
                    const BufferResource& buffer_resource = *pass_resources.get_buffer(resource_desc.resource);
                    const std::optional<BufferTransitionCmd> release_cmd =
                        get_buffer_release_transition(batch, buffer_resource, access, batches, pass_to_batch);

                    push_transition(release_transition_batch, release_cmd);

                    break;
                }
                case RenderGraphResourceType::Texture: {
                    const ImageResource& image_resource = *pass_resources.get_image(resource_desc.resource);
                    const std::optional<ImageTransitionCmd> release_cmd =
                        get_image_release_transition(batch, image_resource, access, batches, pass_to_batch);

                    push_transition(release_transition_batch, release_cmd);

                    break;
                }
                case RenderGraphResourceType::AccelerationStructure: {
                    const AccelerationStructure& accel_struct =
                        *pass_resources.get_acceleration_structure(resource_desc.resource);
                    const std::optional<AccelStructTransitionCmd> release_cmd =
                        get_accel_struct_release_transition(batch, accel_struct, access, batches, pass_to_batch);

                    push_transition(release_transition_batch, release_cmd);

                    break;
                }
                }
            }

            if (!release_transition_batch.transitions.empty())
                batch.commands.push_back(release_transition_batch);
        }
    }

    MIZU_PROFILE_ZONE_END(create_passes_ctx);
}

std::span<const RenderGraphAccessRecord::Link> RenderGraphBuilder::get_access_prevs(
    const RenderGraphAccessRecord& record) const
{
    MIZU_ASSERT(record.prevs_offset + record.prevs_count <= m_access_links.size(), "Invalid access prevs range");
    return std::span(m_access_links).subspan(record.prevs_offset, record.prevs_count);
}

std::span<const RenderGraphAccessRecord::Link> RenderGraphBuilder::get_access_nexts(
    const RenderGraphAccessRecord& record) const
{
    MIZU_ASSERT(record.nexts_offset + record.nexts_count <= m_access_links.size(), "Invalid access nexts range");
    return std::span(m_access_links).subspan(record.nexts_offset, record.nexts_count);
}

const RenderGraphAccessRecord& RenderGraphBuilder::get_access_record(RenderGraphAccessRecord::Link link) const
{
    MIZU_ASSERT(link.is_valid(), "Invalid access link");
    MIZU_ASSERT(link.pass_idx < m_passes.size(), "Invalid pass index {}", link.pass_idx);

    const RenderGraphPassBuilder& pass = m_passes[link.pass_idx];
    MIZU_ASSERT(link.access_idx < pass.m_accesses.size(), "Invalid access index {}", link.access_idx);

    return pass.m_accesses[link.access_idx];
}

RenderGraphAccessRecord& RenderGraphBuilder::get_access_record(RenderGraphAccessRecord::Link link)
{
    MIZU_ASSERT(link.is_valid(), "Invalid access link");
    MIZU_ASSERT(link.pass_idx < m_passes.size(), "Invalid pass index {}", link.pass_idx);

    RenderGraphPassBuilder& pass = m_passes[link.pass_idx];
    MIZU_ASSERT(link.access_idx < pass.m_accesses.size(), "Invalid access index {}", link.access_idx);

    return pass.m_accesses[link.access_idx];
}

static BufferResourceState render_graph_usage_to_buffer_resource_state(RenderGraphResourceUsageBits usage)
{
    switch (usage)
    {
    case RenderGraphResourceUsageBits::None:
        MIZU_UNREACHABLE("Invalid usage bits");
        return BufferResourceState::Undefined;
    case RenderGraphResourceUsageBits::Read:
        return BufferResourceState::ShaderReadOnly;
    case RenderGraphResourceUsageBits::Write:
        return BufferResourceState::UnorderedAccess;
    case RenderGraphResourceUsageBits::AttachmentRead:
    case RenderGraphResourceUsageBits::AttachmentWrite:
        MIZU_UNREACHABLE("Invalid usage bits for buffer");
        return BufferResourceState::Undefined;
    case RenderGraphResourceUsageBits::CopySrc:
        return BufferResourceState::TransferSrc;
    case RenderGraphResourceUsageBits::CopyDst:
        return BufferResourceState::TransferDst;
    case RenderGraphResourceUsageBits::AccelStructScratch:
        return BufferResourceState::AccelStructScratch;
    case RenderGraphResourceUsageBits::IndirectArgument:
        return BufferResourceState::IndirectArgument;
    }
};

static ImageResourceState render_graph_usage_to_image_resource_state(
    RenderGraphResourceUsageBits usage,
    ImageFormat format)
{
    switch (usage)
    {
    case RenderGraphResourceUsageBits::None:
        MIZU_UNREACHABLE("Invalid usage bits");
        return ImageResourceState::Undefined;
    case RenderGraphResourceUsageBits::Read:
        return is_depth_format(format) ? ImageResourceState::DepthStencilReadOnly : ImageResourceState::ShaderReadOnly;
    case RenderGraphResourceUsageBits::Write:
        return ImageResourceState::UnorderedAccess;
    case RenderGraphResourceUsageBits::AttachmentRead:
        MIZU_ASSERT(is_depth_format(format), "AttachmentRead is only valid for depth/stencil images");
        return ImageResourceState::DepthStencilReadOnly;
    case RenderGraphResourceUsageBits::AttachmentWrite: {
        return is_depth_format(format) ? ImageResourceState::DepthStencilAttachment
                                       : ImageResourceState::ColorAttachment;
    }
    case RenderGraphResourceUsageBits::CopySrc:
        return ImageResourceState::TransferSrc;
    case RenderGraphResourceUsageBits::CopyDst:
        return ImageResourceState::TransferDst;
    case RenderGraphResourceUsageBits::AccelStructScratch:
    case RenderGraphResourceUsageBits::IndirectArgument:
        MIZU_UNREACHABLE("Invalid usage bits for image");
        return ImageResourceState::Undefined;
    }
};

static AccelerationStructureResourceState render_graph_usage_to_accel_struct_resource_state(
    RenderGraphResourceUsageBits usage)
{
    switch (usage)
    {
    case RenderGraphResourceUsageBits::None:
        MIZU_UNREACHABLE("Invalid usage bits");
        return AccelerationStructureResourceState::Undefined;
    case RenderGraphResourceUsageBits::Read:
        return AccelerationStructureResourceState::AccelStructRead;
    case RenderGraphResourceUsageBits::Write:
    case RenderGraphResourceUsageBits::AccelStructScratch:
        return AccelerationStructureResourceState::AccelStructWrite;
    case RenderGraphResourceUsageBits::AttachmentRead:
    case RenderGraphResourceUsageBits::AttachmentWrite:
    case RenderGraphResourceUsageBits::CopySrc:
    case RenderGraphResourceUsageBits::CopyDst:
    case RenderGraphResourceUsageBits::IndirectArgument:
        MIZU_UNREACHABLE("Invalid usage bits for acceleration structure");
        return AccelerationStructureResourceState::Undefined;
    }
};

static ImageResourceState render_graph_get_image_appropriate_concurrent_usage_state(
    std::span<const RenderGraphResourceUsageBits> usages,
    ImageFormat format)
{
    bool read_only_usages = true;

    for (RenderGraphResourceUsageBits usage : usages)
    {
        read_only_usages &= render_graph_is_input_resource_usage(usage);
    }

    if (read_only_usages)
    {
        return is_depth_format(format) ? ImageResourceState::DepthStencilReadOnly : ImageResourceState::ShaderReadOnly;
    }

    MIZU_ASSERT(false, "Concurrent usage not supported");
    return ImageResourceState::Undefined;
}

template <typename ResourceT>
struct RenderGraphTransitionTraits;

template <>
struct RenderGraphTransitionTraits<BufferResource>
{
    using StateType = BufferResourceState;
    using CmdType = BufferTransitionCmd;
    using ResourceType = BufferResource;

    static StateType convert_usage(RenderGraphResourceUsageBits usage, const ResourceType&)
    {
        return render_graph_usage_to_buffer_resource_state(usage);
    }

    static StateType get_concurrent_usage_state(
        std::span<const StateType> states,
        std::span<const RenderGraphResourceUsageBits>,
        const ResourceType&)
    {
        // TODO: Revisit
        return states.front();
    }

    static StateType get_external_initial_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.buffer_state().initial_state;
    }

    static StateType get_external_final_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.buffer_state().final_state;
    }
};

template <>
struct RenderGraphTransitionTraits<ImageResource>
{
    using StateType = ImageResourceState;
    using CmdType = ImageTransitionCmd;
    using ResourceType = ImageResource;

    static StateType convert_usage(RenderGraphResourceUsageBits usage, const ResourceType& resource)
    {
        return render_graph_usage_to_image_resource_state(usage, resource.get_format());
    }

    static StateType get_concurrent_usage_state(
        std::span<const StateType>,
        std::span<const RenderGraphResourceUsageBits> usages,
        const ResourceType& resource)
    {
        return render_graph_get_image_appropriate_concurrent_usage_state(usages, resource.get_format());
    }

    static StateType get_external_initial_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.image_state().initial_state;
    }

    static StateType get_external_final_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.image_state().final_state;
    }
};

template <>
struct RenderGraphTransitionTraits<AccelerationStructure>
{
    using StateType = AccelerationStructureResourceState;
    using CmdType = AccelStructTransitionCmd;
    using ResourceType = AccelerationStructure;

    static StateType convert_usage(RenderGraphResourceUsageBits usage, const ResourceType&)
    {
        return render_graph_usage_to_accel_struct_resource_state(usage);
    }

    static StateType get_concurrent_usage_state(
        std::span<const StateType> states,
        std::span<const RenderGraphResourceUsageBits>,
        const ResourceType&)
    {
        // TODO: Revisit
        return states.front();
    }

    static StateType get_external_initial_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.acceleration_structure_state().initial_state;
    }

    static StateType get_external_final_state(const RenderGraphExternalResourceDescription& ext)
    {
        return ext.acceleration_structure_state().final_state;
    }
};

struct RenderGraphBuilderTransitionHelper
{
    template <typename ResourceT>
    static typename RenderGraphTransitionTraits<ResourceT>::StateType get_common_state(
        RenderGraphBuilder& builder,
        const ResourceT& resource,
        std::span<const RenderGraphAccessRecord::Link> links)
    {
        using Traits = RenderGraphTransitionTraits<ResourceT>;
        using StateType = typename Traits::StateType;

        std::vector<StateType> states{};
        std::vector<RenderGraphResourceUsageBits> usages{};
        states.reserve(links.size());
        usages.reserve(links.size());

        for (const RenderGraphAccessRecord::Link& link : links)
        {
            const RenderGraphAccessRecord& record = builder.get_access_record(link);
            states.push_back(Traits::convert_usage(record.usage, resource));
            usages.push_back(record.usage);
        }

        return Traits::get_concurrent_usage_state(states, usages, resource);
    }

    template <typename ResourceT>
    static std::optional<typename RenderGraphTransitionTraits<ResourceT>::CmdType> get_resource_acquire_transition(
        RenderGraphBuilder& builder,
        CommandBufferBatch& batch,
        const ResourceT& resource,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch)
    {
        using Traits = RenderGraphTransitionTraits<ResourceT>;
        using StateType = typename Traits::StateType;

        StateType initial_state = StateType::Undefined;
        StateType final_state = StateType::Undefined;
        std::optional<CommandBufferType> src_queue_type;
        std::optional<CommandBufferType> dst_queue_type;
        ResourceTransitionMode transition_mode = ResourceTransitionMode::Normal;

        const RenderGraphResourceDescription& resource_desc = builder.get_resource_desc(access.resource);
        const std::span<const RenderGraphAccessRecord::Link> prevs = builder.get_access_prevs(access);
        const bool is_first_usage = prevs.empty();
        final_state = Traits::convert_usage(access.usage, resource);

        if (is_first_usage && resource_desc.is_external())
        {
            const RenderGraphExternalResourceDescription& external_desc =
                builder.m_external_resources[resource_desc.external_index];
            initial_state = Traits::get_external_initial_state(external_desc);
        }
        else if (is_first_usage)
        {
            initial_state = StateType::Undefined;
        }
        else if (prevs.size() > 1)
        {
            initial_state = get_common_state<ResourceT>(builder, resource, prevs);
        }
        else
        {
            const RenderGraphAccessRecord& prev_access = builder.get_access_record(prevs[0]);
            const std::span<const RenderGraphAccessRecord::Link> prev_nexts = builder.get_access_nexts(prev_access);
            const size_t prev_batch_idx = pass_to_batch[prev_access.pass_idx];
            const CommandBufferBatch& prev_batch = batches[prev_batch_idx];
            const bool is_cross_queue = prev_batch_idx != batch.idx && prev_batch.type != batch.type;

            if (prev_nexts.size() > 1)
            {
                initial_state = get_common_state<ResourceT>(builder, resource, prev_nexts);
            }
            else if (is_cross_queue && resource_desc.concurrent_usage)
            {
                initial_state = final_state;
            }
            else
            {
                initial_state = Traits::convert_usage(prev_access.usage, resource);

                if (is_cross_queue)
                {
                    src_queue_type = prev_batch.type;
                    dst_queue_type = batch.type;
                    transition_mode = ResourceTransitionMode::Acquire;
                }
            }
        }

        MIZU_ASSERT(final_state != StateType::Undefined, "Invalid final state for resource transition");

        if (initial_state == final_state && transition_mode == ResourceTransitionMode::Normal)
            return std::nullopt;

        return typename Traits::CmdType{
            resource, initial_state, final_state, src_queue_type, dst_queue_type, transition_mode};
    }

    template <typename ResourceT>
    static std::optional<typename RenderGraphTransitionTraits<ResourceT>::CmdType> get_resource_release_transition(
        RenderGraphBuilder& builder,
        CommandBufferBatch& batch,
        const ResourceT& resource,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch)
    {
        using Traits = RenderGraphTransitionTraits<ResourceT>;
        using StateType = typename Traits::StateType;

        StateType initial_state = StateType::Undefined;
        StateType final_state = StateType::Undefined;
        std::optional<CommandBufferType> src_queue_type;
        std::optional<CommandBufferType> dst_queue_type;
        ResourceTransitionMode transition_mode = ResourceTransitionMode::Normal;

        const RenderGraphResourceDescription& resource_desc = builder.get_resource_desc(access.resource);
        const std::span<const RenderGraphAccessRecord::Link> nexts = builder.get_access_nexts(access);
        const bool is_last_usage = nexts.empty();

        initial_state = Traits::convert_usage(access.usage, resource);

        MIZU_ASSERT(initial_state != StateType::Undefined, "Invalid initial state for resource transition");

        if (is_last_usage && resource_desc.is_external())
        {
            const RenderGraphExternalResourceDescription& external_desc =
                builder.m_external_resources[resource_desc.external_index];
            final_state = Traits::get_external_final_state(external_desc);
        }
        else if (is_last_usage)
        {
            return std::nullopt;
        }
        else if (nexts.size() > 1)
        {
            final_state = get_common_state<ResourceT>(builder, resource, nexts);
        }
        else if (nexts.size() == 1)
        {
            const RenderGraphAccessRecord& next_access = builder.get_access_record(nexts[0]);

            if (builder.get_access_prevs(next_access).size() > 1)
                return std::nullopt;

            const size_t next_batch_idx = pass_to_batch[next_access.pass_idx];
            const CommandBufferBatch& next_batch = batches[next_batch_idx];

            if (next_batch_idx != batch.idx && next_batch.type != batch.type)
            {
                final_state = Traits::convert_usage(next_access.usage, resource);

                if (!resource_desc.concurrent_usage)
                {
                    src_queue_type = batch.type;
                    dst_queue_type = next_batch.type;
                    transition_mode = ResourceTransitionMode::Release;
                }
            }
            else
            {
                return std::nullopt;
            }
        }

        if (initial_state == final_state && transition_mode == ResourceTransitionMode::Normal)
            return std::nullopt;

        return typename Traits::CmdType{
            resource, initial_state, final_state, src_queue_type, dst_queue_type, transition_mode};
    }
};

std::optional<BufferTransitionCmd> RenderGraphBuilder::get_buffer_acquire_transition(
    CommandBufferBatch& batch,
    const BufferResource& buffer,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_acquire_transition<BufferResource>(
        *this, batch, buffer, access, batches, pass_to_batch);
}

std::optional<BufferTransitionCmd> RenderGraphBuilder::get_buffer_release_transition(
    CommandBufferBatch& batch,
    const BufferResource& buffer,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_release_transition<BufferResource>(
        *this, batch, buffer, access, batches, pass_to_batch);
}

std::optional<ImageTransitionCmd> RenderGraphBuilder::get_image_acquire_transition(
    CommandBufferBatch& batch,
    const ImageResource& image,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_acquire_transition<ImageResource>(
        *this, batch, image, access, batches, pass_to_batch);
}

std::optional<ImageTransitionCmd> RenderGraphBuilder::get_image_release_transition(
    CommandBufferBatch& batch,
    const ImageResource& image,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_release_transition<ImageResource>(
        *this, batch, image, access, batches, pass_to_batch);
}

std::optional<AccelStructTransitionCmd> RenderGraphBuilder::get_accel_struct_acquire_transition(
    CommandBufferBatch& batch,
    const AccelerationStructure& accel_struct,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_acquire_transition<AccelerationStructure>(
        *this, batch, accel_struct, access, batches, pass_to_batch);
}

std::optional<AccelStructTransitionCmd> RenderGraphBuilder::get_accel_struct_release_transition(
    CommandBufferBatch& batch,
    const AccelerationStructure& accel_struct,
    const RenderGraphAccessRecord& access,
    std::span<const CommandBufferBatch> batches,
    std::span<const size_t> pass_to_batch)
{
    return RenderGraphBuilderTransitionHelper::get_resource_release_transition<AccelerationStructure>(
        *this, batch, accel_struct, access, batches, pass_to_batch);
}

bool RenderGraphBuilder::validate_render_pass_builder(const RenderGraphPassBuilder& pass)
{
    if (!pass.m_has_outputs)
    {
        MIZU_LOG_WARNING("Pass '{}' has no outputs, culling", pass.m_name);
        return false;
    }

    return true;
}

BufferUsageBits RenderGraphBuilder::get_buffer_usage_bits(RenderGraphResourceUsageBits usage)
{
    BufferUsageBits usage_bits = BufferUsageBits::None;

    if (usage & RenderGraphResourceUsageBits::Read)
        usage_bits |= BufferUsageBits::ShaderResource;

    if (usage & RenderGraphResourceUsageBits::Write)
        usage_bits |= BufferUsageBits::UnorderedAccess;

    if (usage & RenderGraphResourceUsageBits::CopySrc)
        usage_bits |= BufferUsageBits::TransferSrc;

    if (usage & RenderGraphResourceUsageBits::CopyDst)
        usage_bits |= BufferUsageBits::TransferDst;

    if (usage & RenderGraphResourceUsageBits::IndirectArgument)
        usage_bits |= BufferUsageBits::IndirectBuffer;

    return usage_bits;
}

ImageUsageBits RenderGraphBuilder::get_image_usage_bits(RenderGraphResourceUsageBits usage)
{
    ImageUsageBits usage_bits = ImageUsageBits::None;

    if (usage & RenderGraphResourceUsageBits::Read)
        usage_bits |= ImageUsageBits::Sampled;

    if (usage & RenderGraphResourceUsageBits::Write)
        usage_bits |= ImageUsageBits::UnorderedAccess;

    if (usage & RenderGraphResourceUsageBits::AttachmentRead)
        usage_bits |= (ImageUsageBits::Attachment | ImageUsageBits::Sampled);

    if (usage & RenderGraphResourceUsageBits::AttachmentWrite)
        usage_bits |= ImageUsageBits::Attachment;

    if (usage & RenderGraphResourceUsageBits::CopySrc)
        usage_bits |= ImageUsageBits::TransferSrc;

    if (usage & RenderGraphResourceUsageBits::CopyDst)
        usage_bits |= ImageUsageBits::TransferDst;

    return usage_bits;
}

} // namespace Mizu
