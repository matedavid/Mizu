#pragma once

#include "render_core/rhi/sampler_state.h"

#include "dx12_core.h"

namespace Mizu::Dx12
{

class Dx12SamplerState : public SamplerState
{
  public:
    Dx12SamplerState(const SamplerStateDescription& options);
    ~Dx12SamplerState() override;

    const SamplerStateDescription& get_description() const override { return m_options; }

    D3D12_CPU_DESCRIPTOR_HANDLE handle() const { return m_handle; }

  private:
    D3D12_CPU_DESCRIPTOR_HANDLE m_handle;

    SamplerStateDescription m_options{};
};

} // namespace Mizu::Dx12