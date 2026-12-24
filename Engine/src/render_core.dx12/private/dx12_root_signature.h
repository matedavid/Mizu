#pragma once

#include <array>
#include <limits>
#include <mutex>
#include <unordered_map>

#include "base/containers/inplace_vector.h"
#include "render_core/rhi/descriptors.h"

#include "dx12_core.h"

namespace Mizu::Dx12
{

struct Dx12DescriptorSetLayoutInfo
{
    static constexpr size_t MAX_RESOURCE_BINDINGS = 16;
    static constexpr size_t MAX_SAMPLER_BINDINGS = 4;

    inplace_vector<DescriptorItem, MAX_RESOURCE_BINDINGS> resource_bindings;
    inplace_vector<DescriptorItem, MAX_SAMPLER_BINDINGS> sampler_bindings;
};

class Dx12DescriptorSetLayoutCache
{
  public:
    DescriptorSetLayoutHandle create(const DescriptorSetLayoutDescription& desc);
    const Dx12DescriptorSetLayoutInfo& get(DescriptorSetLayoutHandle handle) const;
    bool contains(DescriptorSetLayoutHandle handle) const;

  private:
    std::unordered_map<DescriptorSetLayoutKey, DescriptorSetLayoutHandle, LayoutKeyHasher> m_handles{};
    std::unordered_map<DescriptorSetLayoutHandle, Dx12DescriptorSetLayoutInfo> m_cache{};

    mutable std::mutex m_mutex{};
};

struct Dx12RootSignatureInfo
{
    static constexpr uint32_t INVALID_ROOT_PARAM_INDEX = std::numeric_limits<uint32_t>::max();

    uint32_t num_parameters;

    uint32_t num_resource_parameters;
    uint32_t num_sampler_parameters;
    uint32_t num_root_constants;

    uint32_t sampler_parameters_offset;
    uint32_t root_constant_offset;

    uint32_t draw_indirect_index_root_param_index;

    std::array<uint32_t, MAX_DESCRIPTOR_SET_COUNT> resource_root_param_index;
    std::array<uint32_t, MAX_DESCRIPTOR_SET_COUNT> sampler_root_param_index;
};

class Dx12PipelineLayoutCache
{
  public:
    ~Dx12PipelineLayoutCache();

    PipelineLayoutHandle create(const PipelineLayoutDescription& desc);
    ID3D12RootSignature* get(PipelineLayoutHandle handle) const;
    bool contains(PipelineLayoutHandle handle) const;

    ID3D12CommandSignature* get_draw_indirect_command_signature(PipelineLayoutHandle handle);
    ID3D12CommandSignature* get_draw_indexed_indirect_command_signature(PipelineLayoutHandle handle);

    const Dx12RootSignatureInfo& get_root_signature_info(PipelineLayoutHandle handle) const;

  private:
    std::unordered_map<PipelineLayoutKey, PipelineLayoutHandle, LayoutKeyHasher> m_handles{};
    std::unordered_map<PipelineLayoutHandle, ID3D12RootSignature*> m_cache{};
    std::unordered_map<PipelineLayoutHandle, Dx12RootSignatureInfo> m_root_signature_info_cache{};
    std::unordered_map<PipelineLayoutHandle, ID3D12CommandSignature*> m_draw_indirect_command_signature_cache{};
    std::unordered_map<PipelineLayoutHandle, ID3D12CommandSignature*> m_draw_indexed_indirect_command_signature_cache{};

    ID3D12CommandSignature* create_draw_command_signature(
        PipelineLayoutHandle handle,
        D3D12_INDIRECT_ARGUMENT_TYPE draw_argument_type,
        uint32_t byte_stride) const;
};

} // namespace Mizu::Dx12
