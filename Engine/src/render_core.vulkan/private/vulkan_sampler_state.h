#pragma once

#include "render_core/rhi/sampler_state.h"

#include "vulkan_core.h"

namespace Mizu::Vulkan
{

class VulkanSamplerState : public SamplerState
{
  public:
    VulkanSamplerState(const SamplerStateDescription& options);
    ~VulkanSamplerState() override;

    const SamplerStateDescription& get_description() const override { return m_options; }

    VkSampler handle() const { return m_sampler; }

  private:
    VkSampler m_sampler{VK_NULL_HANDLE};
    SamplerStateDescription m_options{};
};

} // namespace Mizu::Vulkan