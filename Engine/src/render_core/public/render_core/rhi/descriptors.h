#pragma once

#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <variant>

#include "base/containers/inplace_vector.h"
#include "base/utils/hash.h"

#include "render_core/definitions/shader_types.h"
#include "render_core/rhi/handle.h"
#include "render_core/rhi/resource_view.h"
#include "render_core/rhi/sampler_state.h"
#include "render_core/rhi/shader.h"

namespace Mizu
{

// Forward declarations
class AccelerationStructure;

// clang-format off
#define MIZU_BEGIN_DESCRIPTOR_SET_LAYOUT(_name)                       \
    struct _name                                                      \
    {                                                                 \
      public:                                                         \
        static std::span<const DescriptorItem> get_layout()           \
        {                                                             \
            static constexpr Mizu::DescriptorItem layout[] = {

#define MIZU_DESCRIPTOR_SET_LAYOUT_TEXTURE_SRV(_binding, _count, _stage) \
    Mizu::DescriptorItem::TextureSrv(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_TEXTURE_UAV(_binding, _count, _stage) \
    Mizu::DescriptorItem::TextureUav(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_CONSTANT_BUFFER(_binding, _count, _stage) \
    Mizu::DescriptorItem::ConstantBuffer(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_STRUCTURED_BUFFER_SRV(_binding, _count, _stage) \
    Mizu::DescriptorItem::StructuredBufferSrv(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_STRUCTURED_BUFFER_UAV(_binding, _count, _stage) \
    Mizu::DescriptorItem::StructuredBufferUav(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_BYTE_ADDRESS_BUFFER_SRV(_binding, _count, _stage) \
    Mizu::DescriptorItem::ByteAddressBufferSrv(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_BYTE_ADDRESS_BUFFER_UAV(_binding, _count, _stage) \
    Mizu::DescriptorItem::ByteAddressBufferUav(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_SAMPLER_STATE(_binding, _count, _stage) \
    Mizu::DescriptorItem::SamplerState(_binding, _count, _stage),

#define MIZU_DESCRIPTOR_SET_LAYOUT_ACCELERATION_STRUCTURE(_binding, _count, _stage) \
    Mizu::DescriptorItem::AccelerationStructure(_binding, _count, _stage),

#define MIZU_END_DESCRIPTOR_SET_LAYOUT() \
    }; return layout; } };
// clang-format on

#define DESCRIPTOR_ITEMS_LIST                                                             \
    X(TextureSrv, ShaderResourceType::TextureSrv, ImageResourceView)                      \
    X(TextureUav, ShaderResourceType::TextureUav, ImageResourceView)                      \
    X(ConstantBuffer, ShaderResourceType::ConstantBuffer, BufferResourceView)             \
    X(StructuredBufferSrv, ShaderResourceType::StructuredBufferSrv, BufferResourceView)   \
    X(StructuredBufferUav, ShaderResourceType::StructuredBufferUav, BufferResourceView)   \
    X(ByteAddressBufferSrv, ShaderResourceType::ByteAddressBufferSrv, BufferResourceView) \
    X(ByteAddressBufferUav, ShaderResourceType::ByteAddressBufferUav, BufferResourceView) \
    X(SamplerState, ShaderResourceType::SamplerState, SamplerHandle)                      \
    X(AccelerationStructure, ShaderResourceType::AccelerationStructure, AccelerationStructureView)

struct DescriptorItem
{
#define X(_name, _type, _value_type)                                                              \
    static constexpr DescriptorItem _name(uint32_t binding, uint32_t count, ShaderType stage)     \
    {                                                                                             \
        return DescriptorItem{.binding = binding, .count = count, .stage = stage, .type = _type}; \
    }

    DESCRIPTOR_ITEMS_LIST

#undef X

    size_t hash() const { return hash_compute(binding, count, stage, type); }
    bool operator==(const DescriptorItem&) const = default;

    uint32_t binding;
    uint32_t count;
    ShaderType stage;
    ShaderResourceType type;
};

// clang-format off
using WriteDescriptorValueT = std::variant<
    BufferResourceView,
    ImageResourceView,
    AccelerationStructureView,
    SamplerHandle>;
// clang-format on

struct WriteDescriptor
{
#define X(_name, _type, _value_type)                                               \
    static WriteDescriptor _name(uint32_t binding, _value_type value)              \
    {                                                                              \
        return WriteDescriptor{.binding = binding, .type = _type, .value = value}; \
    }

    DESCRIPTOR_ITEMS_LIST

#undef X

    uint32_t binding;
    ShaderResourceType type;
    WriteDescriptorValueT value;
};

#undef DESCRIPTOR_ITEMS_LIST

struct PushConstantItem
{
    uint32_t binding;
    uint32_t size;
    ShaderType stage;

    size_t hash() const { return hash_compute(binding, size, stage); }
    bool operator==(const PushConstantItem&) const = default;
};

enum class DescriptorSetAllocationType
{
    Transient,
    Persistent,
    Bindless,
};

constexpr uint32_t BINDLESS_DESCRIPTOR_COUNT = std::numeric_limits<uint32_t>::max();
constexpr size_t INVALID_DESCRIPTOR_HANDLE = std::numeric_limits<size_t>::max();

struct DescriptorSetLayoutHandle
{
    size_t id = INVALID_DESCRIPTOR_HANDLE;

    DescriptorSetLayoutHandle() = default;
    DescriptorSetLayoutHandle(size_t id_) : id(id_) {}

    bool is_valid() const { return id != INVALID_DESCRIPTOR_HANDLE; }

    bool operator==(const DescriptorSetLayoutHandle& other) const { return id == other.id; }
    operator size_t() const { return id; }
};

struct PipelineLayoutHandle
{
    size_t id = INVALID_DESCRIPTOR_HANDLE;

    PipelineLayoutHandle() = default;
    PipelineLayoutHandle(size_t id_) : id(id_) {}

    bool is_valid() const { return id != INVALID_DESCRIPTOR_HANDLE; }

    bool operator==(const PipelineLayoutHandle& other) const { return id == other.id; }
    operator size_t() const { return id; }
};

struct DescriptorSetLayoutDescription
{
    std::span<const DescriptorItem> layout;

    // Only in Vulkan, if we want to apply the binding type based offsets.
    bool vulkan_apply_binding_offsets = true;
};

constexpr uint32_t MAX_DESCRIPTOR_SET_COUNT = 6;
constexpr uint32_t RESERVED_DESCRIPTOR_SET = MAX_DESCRIPTOR_SET_COUNT;
constexpr uint32_t MAX_DESCRIPTOR_ITEMS_PER_SET = 32;

struct PipelineLayoutDescription
{
    std::span<DescriptorSetLayoutHandle> set_layouts;
    std::optional<PushConstantItem> push_constant;
};

struct DescriptorSetLayoutKey
{
    inplace_vector<DescriptorItem, MAX_DESCRIPTOR_ITEMS_PER_SET> items;

    bool operator==(const DescriptorSetLayoutKey&) const = default;

    size_t hash() const
    {
        size_t h = 0;
        for (const DescriptorItem& item : items)
            hash_combine(h, item.hash());

        return h;
    }
};

struct PipelineLayoutKey
{
    inplace_vector<DescriptorSetLayoutHandle, MAX_DESCRIPTOR_SET_COUNT> set_layouts;
    std::optional<PushConstantItem> push_constant;

    bool operator==(const PipelineLayoutKey&) const = default;

    size_t hash() const
    {
        size_t h = 0;
        for (const DescriptorSetLayoutHandle& handle : set_layouts)
            hash_combine(h, handle.id);

        if (push_constant.has_value())
            hash_combine(h, push_constant->hash());

        return h;
    }

    static PipelineLayoutKey create(const PipelineLayoutDescription& desc)
    {
        PipelineLayoutKey key{};
        for (const DescriptorSetLayoutHandle& handle : desc.set_layouts)
            key.set_layouts.push_back(handle);

        key.push_constant = desc.push_constant;

        return key;
    }
};

struct LayoutKeyHasher
{
    template <typename KeyT>
    size_t operator()(const KeyT& key) const
    {
        return key.hash();
    }
};

class DescriptorSet
{
  public:
    virtual ~DescriptorSet() = default;

    virtual void update(std::span<const WriteDescriptor> writes, uint32_t array_offset = 0) = 0;
};

using DescriptorSetHandle = Handle<DescriptorSet>;

} // namespace Mizu

template <>
struct std::hash<Mizu::DescriptorSetLayoutHandle>
{
    size_t operator()(const Mizu::DescriptorSetLayoutHandle& item) const { return item.id; }
};

template <>
struct std::hash<Mizu::PipelineLayoutHandle>
{
    size_t operator()(const Mizu::PipelineLayoutHandle& item) const { return item.id; }
};
