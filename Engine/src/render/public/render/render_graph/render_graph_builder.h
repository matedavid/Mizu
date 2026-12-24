#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "base/containers/inplace_vector.h"
#include "base/debug/assert.h"
#include "base/utils/enum_utils.h"
#include "render_core/rhi/acceleration_structure.h"
#include "render_core/rhi/buffer_resource.h"
#include "render_core/rhi/image_resource.h"
#include "render_core/rhi/render_pass.h"
#include "render_core/rhi/resource_view.h"

#include "mizu_render_module.h"
#include "render/render_graph/render_graph_types.h"

namespace Mizu
{

// Forward declarations
class CommandBuffer;
class RenderGraph;
class RenderGraphTransientMemory;
class RenderGraphResourceRegistry;

enum class RenderGraphPassHint
{
    Raster,
    Compute,
    AsyncCompute,
    Transfer,
    RayTracing,
};

using RenderGraphResourceUsageBitsType = uint8_t;

// clang-format off
enum class RenderGraphResourceUsageBits : RenderGraphResourceUsageBitsType
{
    None               = 0,
    Read               = (1 << 0),
    Write              = (1 << 1),
    AttachmentRead     = (1 << 2),
    AttachmentWrite    = (1 << 3),
    CopySrc            = (1 << 4),
    CopyDst            = (1 << 5),
    AccelStructScratch = (1 << 6),
    IndirectArgument   = (1 << 7),
};
// clang-format on

IMPLEMENT_ENUM_FLAGS_FUNCTIONS(RenderGraphResourceUsageBits, RenderGraphResourceUsageBitsType);
MIZU_META_ENUM_FLAGS(RenderGraphResourceUsageBits);

enum class RenderGraphResourceType
{
    Buffer,
    Texture,
    AccelerationStructure,
};

constexpr size_t INVALID_PASS_IDX = std::numeric_limits<size_t>::max();
constexpr size_t INVALID_PENDING_READ_IDX = std::numeric_limits<size_t>::max();

struct RenderGraphPendingRead
{
    size_t pass_idx = INVALID_PASS_IDX;
    size_t next = INVALID_PENDING_READ_IDX;
};

struct RenderGraphResourceDescription
{
    RenderGraphResource resource{};
    RenderGraphResourceType type{};
    RenderGraphResourceUsageBits usage{};

    typed_bitset<CommandBufferType> used_queue_types{};
    bool concurrent_usage = false;

    static constexpr size_t INVALID_EXTERNAL_RESOURCE_ID = std::numeric_limits<size_t>::max();
    size_t external_index = INVALID_EXTERNAL_RESOURCE_ID;

    size_t first_pass_idx = INVALID_PASS_IDX;
    size_t last_pass_idx = 0;

    size_t last_write_pass = INVALID_PASS_IDX;
    size_t pending_reads_head = INVALID_PENDING_READ_IDX;
    size_t pending_reads_tail = INVALID_PENDING_READ_IDX;

    std::variant<BufferDescription, ImageDescription, AccelerationStructureDescription> desc{};

#define MIZU_IMPLEMENT_RENDER_GRAPH_RESOURCE_DESC_GETTER(_name, _type, _data)                  \
    const _data& _name() const                                                                 \
    {                                                                                          \
        MIZU_ASSERT(                                                                           \
            type == _type && std::holds_alternative<_data>(desc),                              \
            "Trying to get invalid resource description from RenderGraphResourceDescription"); \
        return std::get<_data>(desc);                                                          \
    }                                                                                          \
    _data& _name()                                                                             \
    {                                                                                          \
        MIZU_ASSERT(                                                                           \
            type == _type && std::holds_alternative<_data>(desc),                              \
            "Trying to get invalid resource description from RenderGraphResourceDescription"); \
        return std::get<_data>(desc);                                                          \
    }

    MIZU_IMPLEMENT_RENDER_GRAPH_RESOURCE_DESC_GETTER(buffer, RenderGraphResourceType::Buffer, BufferDescription);
    MIZU_IMPLEMENT_RENDER_GRAPH_RESOURCE_DESC_GETTER(image, RenderGraphResourceType::Texture, ImageDescription);
    MIZU_IMPLEMENT_RENDER_GRAPH_RESOURCE_DESC_GETTER(
        acceleration_structure,
        RenderGraphResourceType::AccelerationStructure,
        AccelerationStructureDescription);

#undef MIZU_IMPLEMENT_RENDER_GRAPH_RESOURCE_DESC_GETTER

    inline bool is_external() const { return external_index != INVALID_EXTERNAL_RESOURCE_ID; }
};

struct RenderGraphExternalResourceDescription
{
    using ExternalResourceValueT =
        std::variant<std::shared_ptr<BufferResource>, std::shared_ptr<ImageResource>, AccelerationStructureHandle>;

    using ExternalResourceStateT = std::
        variant<RenderGraphExternalBufferState, RenderGraphExternalImageState, RenderGraphExternalAccelStructState>;

    ExternalResourceValueT value{};
    ExternalResourceStateT state{};

#define MIZU_IMPLEMENT_RENDER_GRAPH_EXTERNAL_RESOURCE_DESC_GETTER(_name, _data, _state_type)                    \
    _data _name() const                                                                                         \
    {                                                                                                           \
        MIZU_ASSERT(                                                                                            \
            std::holds_alternative<_data>(value),                                                               \
            "Trying to get invalid external resource description from RenderGraphExternalResourceDescription"); \
        return std::get<_data>(value);                                                                          \
    }                                                                                                           \
    _state_type _name##_state() const                                                                           \
    {                                                                                                           \
        MIZU_ASSERT(                                                                                            \
            std::holds_alternative<_state_type>(state),                                                         \
            "Trying to get invalid external resource state from RenderGraphExternalResourceDescription");       \
        return std::get<_state_type>(state);                                                                    \
    }

    MIZU_IMPLEMENT_RENDER_GRAPH_EXTERNAL_RESOURCE_DESC_GETTER(
        buffer,
        std::shared_ptr<BufferResource>,
        RenderGraphExternalBufferState);
    MIZU_IMPLEMENT_RENDER_GRAPH_EXTERNAL_RESOURCE_DESC_GETTER(
        image,
        std::shared_ptr<ImageResource>,
        RenderGraphExternalImageState);
    MIZU_IMPLEMENT_RENDER_GRAPH_EXTERNAL_RESOURCE_DESC_GETTER(
        acceleration_structure,
        AccelerationStructureHandle,
        RenderGraphExternalAccelStructState);

#undef MIZU_IMPLEMENT_RENDER_GRAPH_EXTERNAL_RESOURCE_DESC_GETTER
};

class IPassDataWrapper
{
  public:
    virtual ~IPassDataWrapper() = default;
};

template <typename T>
class PassDataWrapper : public IPassDataWrapper
{
  public:
    PassDataWrapper() : value({}) {}
    T value;
};

struct RenderGraphAccessRecord
{
    RenderGraphResource resource{};
    RenderGraphResourceUsageBits usage{};
    size_t pass_idx;

    struct Link
    {
        size_t pass_idx = INVALID_PASS_IDX;
        size_t access_idx = INVALID_PASS_IDX;

        bool is_valid() const { return pass_idx != INVALID_PASS_IDX && access_idx != INVALID_PASS_IDX; }
    };

    // Filled in RenderGraphBuilder::compile
    size_t prevs_offset = 0;
    size_t prevs_count = 0;
    size_t nexts_offset = 0;
    size_t nexts_count = 0;
};

static constexpr size_t RENDER_GRAPH_MAX_PASS_DEPENDENCIES = 20;

struct BufferTransitionCmd
{
    const BufferResource& resource;
    BufferResourceState initial;
    BufferResourceState final;

    std::optional<CommandBufferType> src_queue_type;
    std::optional<CommandBufferType> dst_queue_type;
    ResourceTransitionMode transition_mode;

    BufferTransitionCmd(const BufferResource& resource_, BufferResourceState initial_, BufferResourceState final_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(std::nullopt)
        , dst_queue_type(std::nullopt)
        , transition_mode(ResourceTransitionMode::Normal)
    {
    }

    BufferTransitionCmd(
        const BufferResource& resource_,
        BufferResourceState initial_,
        BufferResourceState final_,
        std::optional<CommandBufferType> src_queue_type_,
        std::optional<CommandBufferType> dst_queue_type_,
        ResourceTransitionMode transition_mode_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(src_queue_type_)
        , dst_queue_type(dst_queue_type_)
        , transition_mode(transition_mode_)
    {
    }
};

struct ImageTransitionCmd
{
    const ImageResource& resource;
    ImageResourceState initial;
    ImageResourceState final;

    std::optional<CommandBufferType> src_queue_type;
    std::optional<CommandBufferType> dst_queue_type;
    ResourceTransitionMode transition_mode;

    ImageTransitionCmd(const ImageResource& resource_, ImageResourceState initial_, ImageResourceState final_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(std::nullopt)
        , dst_queue_type(std::nullopt)
        , transition_mode(ResourceTransitionMode::Normal)
    {
    }

    ImageTransitionCmd(
        const ImageResource& resource_,
        ImageResourceState initial_,
        ImageResourceState final_,
        std::optional<CommandBufferType> src_queue_type_,
        std::optional<CommandBufferType> dst_queue_type_,
        ResourceTransitionMode transition_mode_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(src_queue_type_)
        , dst_queue_type(dst_queue_type_)
        , transition_mode(transition_mode_)
    {
    }
};

struct AccelStructTransitionCmd
{
    AccelerationStructureHandle resource;
    AccelerationStructureResourceState initial;
    AccelerationStructureResourceState final;

    std::optional<CommandBufferType> src_queue_type;
    std::optional<CommandBufferType> dst_queue_type;
    ResourceTransitionMode transition_mode;

    AccelStructTransitionCmd(
        AccelerationStructureHandle resource_,
        AccelerationStructureResourceState initial_,
        AccelerationStructureResourceState final_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(std::nullopt)
        , dst_queue_type(std::nullopt)
        , transition_mode(ResourceTransitionMode::Normal)
    {
    }

    AccelStructTransitionCmd(
        AccelerationStructureHandle resource_,
        AccelerationStructureResourceState initial_,
        AccelerationStructureResourceState final_,
        std::optional<CommandBufferType> src_queue_type_,
        std::optional<CommandBufferType> dst_queue_type_,
        ResourceTransitionMode transition_mode_)
        : resource(resource_)
        , initial(initial_)
        , final(final_)
        , src_queue_type(src_queue_type_)
        , dst_queue_type(dst_queue_type_)
        , transition_mode(transition_mode_)
    {
    }
};

struct ResourceTransitionBatchCmd
{
    using TransitionCmdT = std::variant<BufferTransitionCmd, ImageTransitionCmd, AccelStructTransitionCmd>;
    std::vector<TransitionCmdT> transitions;
};

class RenderGraphPassResources;

struct PassExecuteCmd
{
    std::string_view name;
    std::function<void(CommandBuffer&, const RenderGraphPassResources&)> func;
    size_t pass_resources_idx;

    PassExecuteCmd(
        std::string_view name_,
        std::function<void(CommandBuffer&, const RenderGraphPassResources&)> func_,
        size_t pass_resources_idx_)
        : name(name_)
        , func(std::move(func_))
        , pass_resources_idx(pass_resources_idx_)
    {
    }
};

using RenderGraphCmd = std::variant<
    BufferTransitionCmd,
    ImageTransitionCmd,
    AccelStructTransitionCmd,
    ResourceTransitionBatchCmd,
    PassExecuteCmd>;

struct CommandBufferBatch
{
    size_t idx;
    CommandBufferType type = CommandBufferType::Graphics;
    std::vector<size_t> pass_indices;

    inplace_vector<size_t, RENDER_GRAPH_MAX_PASS_DEPENDENCIES> outgoing_batch_indices;
    inplace_vector<size_t, RENDER_GRAPH_MAX_PASS_DEPENDENCIES> incoming_batch_indices;

    bool sealed = false;

    std::vector<RenderGraphCmd> commands;
    std::shared_ptr<CommandBuffer> command_buffer;
};

class MIZU_RENDER_API RenderGraphPassResources
{
  public:
    std::shared_ptr<BufferResource> get_buffer(RenderGraphResource resource) const;
    std::shared_ptr<ImageResource> get_image(RenderGraphResource resource) const;
    AccelerationStructureHandle get_acceleration_structure(RenderGraphResource resource) const;

    FramebufferAttachment get_framebuffer_attachment(
        RenderGraphResource resource,
        LoadOperation load_op,
        StoreOperation store_op,
        glm::vec4 clear_value = glm::vec4(0.0f)) const;

  private:
    void add_resource(
        RenderGraphResource resource,
        std::weak_ptr<BufferResource> buffer,
        RenderGraphResourceUsageBits usage);
    void add_resource(
        RenderGraphResource resource,
        std::weak_ptr<ImageResource> image,
        RenderGraphResourceUsageBits usage);
    void add_resource(
        RenderGraphResource resource,
        AccelerationStructureHandle accel_struct,
        RenderGraphResourceUsageBits usage);

    struct BufferResourceUsage
    {
        std::weak_ptr<BufferResource> resource;
        RenderGraphResourceUsageBits usage;
    };

    struct ImageResourceUsage
    {
        std::weak_ptr<ImageResource> resource;
        RenderGraphResourceUsageBits usage;
    };

    struct AccelerationStructureResourceUsage
    {
        AccelerationStructureHandle resource;
        RenderGraphResourceUsageBits usage;
    };

    std::unordered_map<RenderGraphResource, BufferResourceUsage> m_buffer_map;
    std::unordered_map<RenderGraphResource, ImageResourceUsage> m_image_map;
    std::unordered_map<RenderGraphResource, AccelerationStructureResourceUsage> m_accel_struct_map;

    friend class RenderGraphBuilder;
};

class RenderGraphBuilder;

class MIZU_RENDER_API RenderGraphPassBuilder
{
  public:
    RenderGraphPassBuilder(RenderGraphBuilder& builder, std::string_view name, size_t pass_idx);

    void set_hint(RenderGraphPassHint hint);

    RenderGraphResource read(RenderGraphResource resource);
    RenderGraphResource write(RenderGraphResource resource);
    RenderGraphResource attachment_read(RenderGraphResource resource);
    RenderGraphResource attachment_write(RenderGraphResource resource);
    RenderGraphResource copy_src(RenderGraphResource resource);
    RenderGraphResource copy_dst(RenderGraphResource resource);
    RenderGraphResource accel_struct_scratch(RenderGraphResource resource);
    RenderGraphResource indirect_argument(RenderGraphResource resource);

    FramebufferInfo get_framebuffer_info() const;

    std::span<const RenderGraphAccessRecord> get_access_records() const;

  private:
    RenderGraphBuilder& m_builder;
    RenderGraphPassHint m_hint;
    std::string_view m_name;
    size_t m_pass_idx;
    bool m_has_outputs;

    inplace_vector<size_t, RENDER_GRAPH_MAX_PASS_DEPENDENCIES> m_pass_outputs;
    inplace_vector<size_t, RENDER_GRAPH_MAX_PASS_DEPENDENCIES> m_pass_inputs;

    static constexpr size_t MAX_ACCESS_RECORDS_PER_PASS = 20;
    inplace_vector<RenderGraphAccessRecord, MAX_ACCESS_RECORDS_PER_PASS> m_accesses;

    std::unique_ptr<IPassDataWrapper> m_pass_data_wrapper;
    std::function<void(CommandBuffer&, const RenderGraphPassResources&)> m_execute_func;

    RenderGraphResource add_resource_access(RenderGraphResource resource, RenderGraphResourceUsageBits usage);
    void populate_dependency_info(RenderGraphAccessRecord& record, RenderGraphResourceDescription& desc);

    template <typename T>
    T& create_pass_data_wrapper()
    {
        m_pass_data_wrapper = std::make_unique<PassDataWrapper<T>>();
        return static_cast<PassDataWrapper<T>&>(*m_pass_data_wrapper).value;
    }

    void set_execute_func(std::function<void(CommandBuffer&, const RenderGraphPassResources&)>&& func)
    {
        m_execute_func = func;
    }

    friend class RenderGraphBuilder;
};

template <typename DataT>
using RenderGraphSetupFunc = std::function<void(RenderGraphPassBuilder&, DataT& data)>;
template <typename DataT>
using RenderGraphExecuteFunc = std::function<void(CommandBuffer&, const DataT&, const RenderGraphPassResources&)>;

struct RenderGraphBuilderConfig
{
    bool async_compute_enabled = true;
    bool async_copy_enabled = false;
};

struct RenderGraphBuilderCompileOptions
{
    RenderGraphTransientMemory& transient_memory;
    RenderGraphResourceRegistry& resource_registry;

    RenderGraphBuilderCompileOptions(
        RenderGraphTransientMemory& transient_memory_,
        RenderGraphResourceRegistry& resource_registry_)
        : transient_memory(transient_memory_)
        , resource_registry(resource_registry_)
    {
    }
};

class MIZU_RENDER_API RenderGraphBuilder
{
  public:
    RenderGraphBuilder(RenderGraphBuilderConfig config = {});

    RenderGraphBuilder(const RenderGraphBuilder& other) = delete;
    RenderGraphBuilder& operator=(const RenderGraphBuilder& other) = delete;

    void reset();

    RenderGraphResource create_buffer(BufferDescription desc);
    RenderGraphResource create_constant_buffer(uint64_t size, std::string name);
    RenderGraphResource create_structured_buffer(uint64_t size, uint64_t stride, std::string name);

    template <typename T>
    RenderGraphResource create_constant_buffer(std::string name)
    {
        return create_constant_buffer(sizeof(T), name);
    }

    template <typename T>
    RenderGraphResource create_structured_buffer(uint64_t count, std::string name)
    {
        const uint64_t size = sizeof(T) * count;
        return create_structured_buffer(size, sizeof(T), name);
    }

    RenderGraphResource create_texture(ImageDescription desc);
    RenderGraphResource create_texture2d(uint32_t width, uint32_t height, ImageFormat format, std::string name);

    RenderGraphResource register_external_buffer(
        std::shared_ptr<BufferResource> buffer,
        RenderGraphExternalBufferState state);
    RenderGraphResource register_external_texture(
        std::shared_ptr<ImageResource> image,
        RenderGraphExternalImageState state);
    RenderGraphResource register_external_acceleration_structure(
        AccelerationStructureHandle acceleration_structure,
        RenderGraphExternalAccelStructState state);

    const BufferDescription& get_buffer_desc(RenderGraphResource resource) const;
    const ImageDescription& get_image_desc(RenderGraphResource resource) const;

    void set_deferred_buffer_size(RenderGraphResource resource, uint64_t size);

    template <typename DataT>
    void add_pass(
        std::string_view name,
        const RenderGraphSetupFunc<DataT>& setup_func,
        RenderGraphExecuteFunc<DataT> execute_func)
    {
        RenderGraphPassBuilder& pass_builder = m_passes.emplace_back(*this, name, m_passes.size());

        DataT& pass_data = pass_builder.create_pass_data_wrapper<DataT>();
        setup_func(pass_builder, pass_data);

        pass_builder.set_execute_func(
            [pass_data, execute_func](CommandBuffer& command, const RenderGraphPassResources& resources) {
                execute_func(command, pass_data, resources);
            });
    }

    void compile(RenderGraph& graph, const RenderGraphBuilderCompileOptions& options);

  private:
    RenderGraphBuilderConfig m_config;
    std::vector<RenderGraphResourceDescription> m_resources;
    std::vector<RenderGraphPassBuilder> m_passes;

    std::vector<RenderGraphExternalResourceDescription> m_external_resources;

    std::vector<RenderGraphPendingRead> m_pending_reads;
    std::vector<RenderGraphAccessRecord::Link> m_access_links;

    friend struct RenderGraphBuilderTransitionHelper;

    std::optional<BufferTransitionCmd> get_buffer_acquire_transition(
        CommandBufferBatch& batch,
        const BufferResource& buffer,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);
    std::optional<BufferTransitionCmd> get_buffer_release_transition(
        CommandBufferBatch& batch,
        const BufferResource& buffer,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);

    std::optional<ImageTransitionCmd> get_image_acquire_transition(
        CommandBufferBatch& batch,
        const ImageResource& image,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);
    std::optional<ImageTransitionCmd> get_image_release_transition(
        CommandBufferBatch& batch,
        const ImageResource& image,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);

    std::optional<AccelStructTransitionCmd> get_accel_struct_acquire_transition(
        CommandBufferBatch& batch,
        AccelerationStructureHandle accel_struct,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);
    std::optional<AccelStructTransitionCmd> get_accel_struct_release_transition(
        CommandBufferBatch& batch,
        AccelerationStructureHandle accel_struct,
        const RenderGraphAccessRecord& access,
        std::span<const CommandBufferBatch> batches,
        std::span<const size_t> pass_to_batch);

    static bool validate_render_pass_builder(const RenderGraphPassBuilder& pass);

    static BufferUsageBits get_buffer_usage_bits(RenderGraphResourceUsageBits usage);
    static ImageUsageBits get_image_usage_bits(RenderGraphResourceUsageBits usage);

    const RenderGraphAccessRecord& get_access_record(RenderGraphAccessRecord::Link link) const;
    RenderGraphAccessRecord& get_access_record(RenderGraphAccessRecord::Link link);

    std::span<const RenderGraphAccessRecord::Link> get_access_prevs(const RenderGraphAccessRecord& record) const;
    std::span<const RenderGraphAccessRecord::Link> get_access_nexts(const RenderGraphAccessRecord& record) const;

    inline const RenderGraphResourceDescription& get_resource_desc(RenderGraphResource resource) const
    {
        MIZU_ASSERT(
            resource.id != INVALID_RENDER_GRAPH_RESOURCE && resource.id < m_resources.size(),
            "Invalid RenderGraphResource with id {}",
            resource.id);
        return m_resources[resource.id];
    }

    inline RenderGraphResourceDescription& get_resource_desc(RenderGraphResource resource)
    {
        MIZU_ASSERT(
            resource.id != INVALID_RENDER_GRAPH_RESOURCE && resource.id < m_resources.size(),
            "Invalid RenderGraphResource with id {}",
            resource.id);
        return m_resources[resource.id];
    }

    inline const RenderGraphExternalResourceDescription& get_external_resource_desc(RenderGraphResource resource) const
    {
        const RenderGraphResourceDescription& resource_desc = get_resource_desc(resource);
        MIZU_ASSERT(
            resource_desc.is_external() && resource_desc.external_index < m_external_resources.size(),
            "Invalid external RenderGraphResource with id {}",
            resource.id);
        return m_external_resources[resource_desc.external_index];
    }

    friend class RenderGraphPassBuilder;
};

} // namespace Mizu
