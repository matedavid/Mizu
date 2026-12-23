#include "dx12_sampler_state.h"

#include <algorithm>

#include "dx12_context.h"
#include "dx12_types.h"

namespace Mizu::Dx12
{

Dx12SamplerState::Dx12SamplerState(const SamplerStateDescription& options) : m_options(options)
{
    m_handle = Dx12Context.sampler_heap->allocate();

    D3D12_SAMPLER_DESC sampler_desc{};
    sampler_desc.Filter = get_dx12_filter(m_options.minification_filter, m_options.magnification_filter);
    sampler_desc.AddressU = get_dx12_sampler_address_mode(m_options.address_mode_u);
    sampler_desc.AddressV = get_dx12_sampler_address_mode(m_options.address_mode_v);
    sampler_desc.AddressW = get_dx12_sampler_address_mode(m_options.address_mode_w);
    sampler_desc.MipLODBias = 0.0f;
    sampler_desc.MaxAnisotropy = 0;
    sampler_desc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    std::ranges::copy(get_dx12_border_color(m_options.border_color), sampler_desc.BorderColor);
    sampler_desc.MinLOD = m_options.min_lod;
    sampler_desc.MaxLOD = m_options.max_lod;

    Dx12Context.device->handle()->CreateSampler(&sampler_desc, m_handle);
}

Dx12SamplerState::~Dx12SamplerState()
{
    Dx12Context.sampler_heap->free(m_handle);
}

} // namespace Mizu::Dx12