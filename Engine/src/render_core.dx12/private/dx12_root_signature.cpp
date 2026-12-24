#include "dx12_root_signature.h"

#include <algorithm>

#include "base/debug/logging.h"
#include "render_core/rhi/command_buffer.h"
#include "render_core/rhi/descriptors.h"

#include "dx12_context.h"
#include "dx12_shader.h"

namespace Mizu::Dx12
{

//
// Dx12DescriptorSetLayoutCache
//

DescriptorSetLayoutHandle Dx12DescriptorSetLayoutCache::create(const DescriptorSetLayoutDescription& desc)
{
    DescriptorSetLayoutKey key{};
    for (const DescriptorItem& item : desc.layout)
    {
        key.items.push_back(item);
    }

    const std::lock_guard lock(m_mutex);

    if (const auto it = m_handles.find(key); it != m_handles.end())
    {
        return it->second;
    }

    Dx12DescriptorSetLayoutInfo descriptor_layout_info{};

    for (const DescriptorItem& item : key.items)
    {
        if (item.type == ShaderResourceType::SamplerState)
        {
            descriptor_layout_info.sampler_bindings.push_back(item);
        }
        else
        {
            descriptor_layout_info.resource_bindings.push_back(item);
        }
    }

    std::sort(
        descriptor_layout_info.resource_bindings.begin(),
        descriptor_layout_info.resource_bindings.end(),
        [](const DescriptorItem& a, const DescriptorItem& b) {
            if (a.binding != b.binding)
            {
                return a.binding < b.binding;
            }

            // Order is: SRV -> UAV -> CBV
            const D3D12_DESCRIPTOR_RANGE_TYPE a_type = Dx12Shader::get_dx12_descriptor_type(a.type);
            const D3D12_DESCRIPTOR_RANGE_TYPE b_type = Dx12Shader::get_dx12_descriptor_type(b.type);

            return a_type < b_type;
        });

    std::sort(
        descriptor_layout_info.sampler_bindings.begin(),
        descriptor_layout_info.sampler_bindings.end(),
        [](const DescriptorItem& a, const DescriptorItem& b) { return a.binding < b.binding; });

    const DescriptorSetLayoutHandle handle{m_cache.size()};
    m_cache.insert({handle, descriptor_layout_info});
    m_handles.emplace(key, handle);

    return handle;
}

const Dx12DescriptorSetLayoutInfo& Dx12DescriptorSetLayoutCache::get(DescriptorSetLayoutHandle handle) const
{
    const std::lock_guard lock(m_mutex);

    const auto it = m_cache.find(handle);
    MIZU_ASSERT(it != m_cache.end(), "Dx12DescriptorSetLayoutCache does not contain handle {}", handle.id);
    return it->second;
}

bool Dx12DescriptorSetLayoutCache::contains(DescriptorSetLayoutHandle handle) const
{
    const std::lock_guard lock(m_mutex);
    return m_cache.find(handle) != m_cache.end();
}

//
// Dx12PipelineLayoutCache
//

Dx12PipelineLayoutCache::~Dx12PipelineLayoutCache()
{
    for (const auto& [_, command_signature] : m_draw_indirect_command_signature_cache)
    {
        command_signature->Release();
    }

    for (const auto& [_, command_signature] : m_draw_indexed_indirect_command_signature_cache)
    {
        command_signature->Release();
    }

    for (const auto& [_, layout] : m_cache)
    {
        layout->Release();
    }
}

PipelineLayoutHandle Dx12PipelineLayoutCache::create(const PipelineLayoutDescription& desc)
{
    const PipelineLayoutKey key = PipelineLayoutKey::create(desc);

    if (const auto it = m_handles.find(key); it != m_handles.end())
    {
        MIZU_LOG_WARNING("Pipeline layout with handle '{}' has already been created", it->second.id);
        return it->second;
    }

    std::unordered_map<uint32_t, std::vector<DescriptorItem>> space_to_resource_bindings;
    std::unordered_map<uint32_t, std::vector<DescriptorItem>> space_to_sampler_bindings;
    std::vector<PushConstantItem> push_constant_items;

    for (uint32_t space = 0; space < desc.set_layouts.size(); ++space)
    {
        const DescriptorSetLayoutHandle set_layout_handle = desc.set_layouts[space];
        if (!set_layout_handle.is_valid())
            continue;

        std::vector<DescriptorItem>& resource_bindings = space_to_resource_bindings.insert({space, {}}).first->second;
        std::vector<DescriptorItem>& sampler_bindings = space_to_sampler_bindings.insert({space, {}}).first->second;

        const Dx12DescriptorSetLayoutInfo& info = Dx12Context.descriptor_set_layout_cache->get(set_layout_handle);

        for (const DescriptorItem& item : info.resource_bindings)
        {
            resource_bindings.push_back(item);
        }

        for (const DescriptorItem& item : info.sampler_bindings)
        {
            sampler_bindings.push_back(item);
        }
    }

    if (desc.push_constant.has_value())
    {
        push_constant_items.push_back(*desc.push_constant);
    }

    // Order of D3D12_ROOT_PARAMETER:
    // - Set 0 SRV_UAV_CBV DescriptorTable
    // - Set 1 SRV_UAV_CBV DescriptorTable
    // - ... Rest of SRV_UAV_CBV DescriptorTable sets
    // - Set 0 Sampler DescriptorTable
    // - Set 1 Sampler DescriptorTable
    // - ... Rest of Sampler DescriptorTable sets
    // - RootConstant

    // Descriptor tables and the push constant, plus the reserved draw index root constant added at the end
    constexpr size_t MAX_NUM_ROOT_PARAMETERS = 12;
    inplace_vector<D3D12_ROOT_PARAMETER1, MAX_NUM_ROOT_PARAMETERS> root_parameters;

    constexpr size_t MAX_DESCRIPTOR_RANGES = 16;
    constexpr size_t MAX_DESCRIPTOR_TABLES = 12;
    using RangesVec = inplace_vector<D3D12_DESCRIPTOR_RANGE1, MAX_DESCRIPTOR_RANGES>;
    std::array<RangesVec, MAX_DESCRIPTOR_TABLES> descriptor_ranges_vec;
    uint32_t ranges_vec_index = 0;

    uint32_t num_resource_parameters = 0;
    uint32_t num_sampler_parameters = 0;

    std::array<uint32_t, MAX_DESCRIPTOR_SET_COUNT> resource_root_param_index;
    std::array<uint32_t, MAX_DESCRIPTOR_SET_COUNT> sampler_root_param_index;
    resource_root_param_index.fill(Dx12RootSignatureInfo::INVALID_ROOT_PARAM_INDEX);
    sampler_root_param_index.fill(Dx12RootSignatureInfo::INVALID_ROOT_PARAM_INDEX);

    const auto add_descriptor_range = [&](std::unordered_map<uint32_t, std::vector<DescriptorItem>>& binding_map,
                                          std::array<uint32_t, MAX_DESCRIPTOR_SET_COUNT>& root_param_index_out) {
        for (auto& [space, bindings] : binding_map)
        {
            if (bindings.empty())
                continue;

            MIZU_ASSERT(
                space < MAX_DESCRIPTOR_SET_COUNT, "Descriptor set space {} exceeds MAX_DESCRIPTOR_SET_COUNT", space);
            root_param_index_out[space] = static_cast<uint32_t>(root_parameters.size());

            ShaderType shader_stage_bits = static_cast<ShaderType>(0);
            RangesVec& ranges = descriptor_ranges_vec[ranges_vec_index++];

            bool is_bindless = false;
            for (const DescriptorItem& item : bindings)
            {
                uint32_t descriptor_count = item.count;
                shader_stage_bits |= item.stage;
                const D3D12_DESCRIPTOR_RANGE_TYPE range_type = Dx12Shader::get_dx12_descriptor_type(item.type);

                const auto is_array_resource_type = [](ShaderResourceType type) -> bool {
                    return type == ShaderResourceType::TextureSrv;
                };

                if (descriptor_count == BINDLESS_DESCRIPTOR_COUNT && is_array_resource_type(item.type))
                {
                    descriptor_count = UINT32_MAX;
                    is_bindless = true;
                }

                D3D12_DESCRIPTOR_RANGE1 range{};
                range.RangeType = range_type;
                range.NumDescriptors = descriptor_count;
                range.BaseShaderRegister = item.binding;
                range.RegisterSpace = space;
                range.Flags =
                    is_bindless
                        ? (D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE | D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE)
                        : D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
                range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                ranges.push_back(range);
            }

            // is_bindless -> layout_bindings.size() == 1
            MIZU_ASSERT(
                !is_bindless || bindings.size() == 1,
                "Currently only supporting one descriptor binding for bindless layouts");

            MIZU_ASSERT(static_cast<ShaderTypeBitsType>(shader_stage_bits) != 0, "Invalid shader type bits");

            D3D12_ROOT_PARAMETER1 root_parameter{};
            root_parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            root_parameter.ShaderVisibility = Dx12Shader::get_dx12_shader_stage_bits(shader_stage_bits);
            root_parameter.DescriptorTable.NumDescriptorRanges = static_cast<uint32_t>(ranges.size());
            root_parameter.DescriptorTable.pDescriptorRanges = ranges.data();

            root_parameters.push_back(root_parameter);
        }
    };

    add_descriptor_range(space_to_resource_bindings, resource_root_param_index);
    num_resource_parameters = static_cast<uint32_t>(root_parameters.size());

    add_descriptor_range(space_to_sampler_bindings, sampler_root_param_index);
    num_sampler_parameters = static_cast<uint32_t>(root_parameters.size()) - num_resource_parameters;

    MIZU_ASSERT(push_constant_items.size() <= 1, "Currently only supporting one push constant per root signature");

    for (const PushConstantItem& item : push_constant_items)
    {
        MIZU_ASSERT(item.size % 4 == 0, "Push constant size must be a multiple of 4");

        // In dxil, push constants are lowered to cbuffers, so the register comes from the shader reflection. It can't
        // be derived from the other bindings, because slang assigns the registers over all the push constants declared
        // in the module, not just the one used by this entry point.
        D3D12_ROOT_PARAMETER1 root_parameter{};
        root_parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        root_parameter.ShaderVisibility = Dx12Shader::get_dx12_shader_stage_bits(item.stage);
        root_parameter.Constants.ShaderRegister = item.binding;
        root_parameter.Constants.RegisterSpace = 0;
        root_parameter.Constants.Num32BitValues = static_cast<uint32_t>(item.size / 4u);

        root_parameters.push_back(root_parameter);
    }

    constexpr uint32_t DRAW_INDIRECT_INDEX_ROOT_CONSTANT_REGISTER = 0;
    constexpr uint32_t DRAW_INDIRECT_INDEX_ROOT_CONSTANT_SPACE = RESERVED_DESCRIPTOR_SET;

    // Draw index root constant, written per draw by the command signature of draw_indexed_indirect.
    const uint32_t draw_indirect_index_root_param_index = static_cast<uint32_t>(root_parameters.size());
    {
        D3D12_ROOT_PARAMETER1 root_parameter{};
        root_parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        root_parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        root_parameter.Constants.ShaderRegister = DRAW_INDIRECT_INDEX_ROOT_CONSTANT_REGISTER;
        root_parameter.Constants.RegisterSpace = DRAW_INDIRECT_INDEX_ROOT_CONSTANT_SPACE;
        root_parameter.Constants.Num32BitValues = 1;

        root_parameters.push_back(root_parameter);
    }

    D3D12_VERSIONED_ROOT_SIGNATURE_DESC root_signature_desc{};
    root_signature_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    root_signature_desc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    root_signature_desc.Desc_1_1.NumParameters = static_cast<uint32_t>(root_parameters.size());
    root_signature_desc.Desc_1_1.pParameters = root_parameters.data();
    root_signature_desc.Desc_1_1.NumStaticSamplers = 0;
    root_signature_desc.Desc_1_1.pStaticSamplers = nullptr;

    Dx12RootSignatureInfo root_signature_info{};
    root_signature_info.num_parameters = static_cast<uint32_t>(root_parameters.size());
    root_signature_info.num_resource_parameters = num_resource_parameters;
    root_signature_info.num_sampler_parameters = num_sampler_parameters;
    root_signature_info.num_root_constants = static_cast<uint32_t>(push_constant_items.size());
    root_signature_info.sampler_parameters_offset = num_resource_parameters;
    root_signature_info.root_constant_offset = num_resource_parameters + num_sampler_parameters;
    root_signature_info.draw_indirect_index_root_param_index = draw_indirect_index_root_param_index;
    root_signature_info.resource_root_param_index = resource_root_param_index;
    root_signature_info.sampler_root_param_index = sampler_root_param_index;

    ID3DBlob *signature = nullptr, *error = nullptr;
    D3D12SerializeVersionedRootSignature(&root_signature_desc, &signature, &error);
    if (error)
    {
        MIZU_LOG_ERROR("Error serializing RootSignature: {}", static_cast<const char*>(error->GetBufferPointer()));
        MIZU_UNREACHABLE("Failed to call D3D12SerializeVersionedRootSignature");
    }

    ID3D12RootSignature* root_signature;
    DX12_CHECK(Dx12Context.device->handle()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&root_signature)));

    if (signature != nullptr)
        signature->Release();
    if (error != nullptr)
        error->Release();

    const PipelineLayoutHandle handle{m_cache.size()};
    m_cache.insert({handle, root_signature});
    m_handles.emplace(key, handle);
    m_root_signature_info_cache.insert({handle, root_signature_info});

    return handle;
}

ID3D12RootSignature* Dx12PipelineLayoutCache::get(PipelineLayoutHandle handle) const
{
    MIZU_ASSERT(contains(handle), "Dx12PipelineLayoutCache does not contain handle {}", handle.id);
    return m_cache.find(handle)->second;
}

bool Dx12PipelineLayoutCache::contains(PipelineLayoutHandle handle) const
{
    return m_cache.find(handle) != m_cache.end();
}

ID3D12CommandSignature* Dx12PipelineLayoutCache::get_draw_indirect_command_signature(PipelineLayoutHandle handle)
{
    const auto it = m_draw_indirect_command_signature_cache.find(handle);
    if (it != m_draw_indirect_command_signature_cache.end())
        return it->second;

    ID3D12CommandSignature* command_signature =
        create_draw_command_signature(handle, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, sizeof(DrawIndirectCommand));

    m_draw_indirect_command_signature_cache.insert({handle, command_signature});

    return command_signature;
}

ID3D12CommandSignature* Dx12PipelineLayoutCache::get_draw_indexed_indirect_command_signature(
    PipelineLayoutHandle handle)
{
    const auto it = m_draw_indexed_indirect_command_signature_cache.find(handle);
    if (it != m_draw_indexed_indirect_command_signature_cache.end())
        return it->second;

    ID3D12CommandSignature* command_signature = create_draw_command_signature(
        handle, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, sizeof(DrawIndexedIndirectCommand));

    m_draw_indexed_indirect_command_signature_cache.insert({handle, command_signature});

    return command_signature;
}

ID3D12CommandSignature* Dx12PipelineLayoutCache::create_draw_command_signature(
    PipelineLayoutHandle handle,
    D3D12_INDIRECT_ARGUMENT_TYPE draw_argument_type,
    uint32_t byte_stride) const
{
    const Dx12RootSignatureInfo& root_signature_info = get_root_signature_info(handle);

    std::array<D3D12_INDIRECT_ARGUMENT_DESC, 2> argument_descs{};
    argument_descs[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    argument_descs[0].Constant.RootParameterIndex = root_signature_info.draw_indirect_index_root_param_index;
    argument_descs[0].Constant.DestOffsetIn32BitValues = 0;
    argument_descs[0].Constant.Num32BitValuesToSet = 1;
    argument_descs[1].Type = draw_argument_type;

    D3D12_COMMAND_SIGNATURE_DESC command_signature_desc{};
    command_signature_desc.ByteStride = byte_stride;
    command_signature_desc.NumArgumentDescs = static_cast<uint32_t>(argument_descs.size());
    command_signature_desc.pArgumentDescs = argument_descs.data();
    command_signature_desc.NodeMask = 0;

    ID3D12CommandSignature* command_signature = nullptr;
    DX12_CHECK(Dx12Context.device->handle()->CreateCommandSignature(
        &command_signature_desc, get(handle), IID_PPV_ARGS(&command_signature)));

    return command_signature;
}

const Dx12RootSignatureInfo& Dx12PipelineLayoutCache::get_root_signature_info(PipelineLayoutHandle handle) const
{
    const auto it = m_root_signature_info_cache.find(handle);
    MIZU_ASSERT(
        it != m_root_signature_info_cache.end(), "Dx12PipelineLayoutCache does not contain handle {}", handle.id);
    return it->second;
}

} // namespace Mizu::Dx12
