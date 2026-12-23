#include "vulkan_sampler_state.h"

#include "vulkan_context.h"
#include "vulkan_core.h"
#include "vulkan_types.h"

namespace Mizu::Vulkan
{

VulkanSamplerState::VulkanSamplerState(const SamplerStateDescription& options) : m_options(options)
{
    // TODO: Still a lot of parameters need to be configured
    VkSamplerCreateInfo sampler_create_info{};
    sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_create_info.magFilter = get_vulkan_filter(m_options.magnification_filter);
    sampler_create_info.minFilter = get_vulkan_filter(m_options.minification_filter);
    sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_create_info.addressModeU = get_vulkan_sampler_address_mode(m_options.address_mode_u);
    sampler_create_info.addressModeV = get_vulkan_sampler_address_mode(m_options.address_mode_v);
    sampler_create_info.addressModeW = get_vulkan_sampler_address_mode(m_options.address_mode_w);
    sampler_create_info.mipLodBias = 0.0f;
    sampler_create_info.anisotropyEnable = VK_FALSE;
    sampler_create_info.maxAnisotropy = 0.0f;
    sampler_create_info.compareEnable = VK_FALSE;
    sampler_create_info.compareOp = VK_COMPARE_OP_ALWAYS;
    sampler_create_info.minLod = m_options.min_lod;
    sampler_create_info.maxLod = m_options.max_lod;
    sampler_create_info.borderColor = get_vulkan_border_color(m_options.border_color);
    sampler_create_info.unnormalizedCoordinates = VK_FALSE;

    VK_CHECK(vkCreateSampler(VulkanContext.device->handle(), &sampler_create_info, nullptr, &m_sampler));
}

VulkanSamplerState::~VulkanSamplerState()
{
    vkDestroySampler(VulkanContext.device->handle(), m_sampler, nullptr);
}

} // namespace Mizu::Vulkan