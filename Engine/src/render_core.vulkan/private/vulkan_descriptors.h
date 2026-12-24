#pragma once

#include <mutex>
#include <vector>

#include "render_core/rhi/descriptors.h"

#include "vulkan_core.h"

namespace Mizu::Vulkan
{

class VulkanDescriptorManager;

class VulkanDescriptorSet : public DescriptorSet
{
  public:
    VulkanDescriptorSet(
        VkDescriptorSet descriptor_set,
        VulkanDescriptorManager& manager,
        DescriptorSetAllocationType type);
    ~VulkanDescriptorSet() override;

    void update(std::span<const WriteDescriptor> writes, uint32_t array_offset = 0) override;

    VkDescriptorSet handle() const { return m_descriptor_set; }

  private:
    VkDescriptorSet m_descriptor_set{VK_NULL_HANDLE};
    VulkanDescriptorManager& m_manager;
    DescriptorSetAllocationType m_type;
};

struct VulkanDescriptorManagerDescription
{
    std::span<VkDescriptorPoolSize> transient_pool_sizes;
    std::span<VkDescriptorPoolSize> persistent_pool_sizes;
    std::span<VkDescriptorPoolSize> bindless_pool_sizes;

    uint32_t num_transient_pools;
};

class VulkanDescriptorManager
{
  public:
    static constexpr uint32_t MAX_DESCRIPTOR_SETS = 1024;

    VulkanDescriptorManager(const VulkanDescriptorManagerDescription& desc);
    ~VulkanDescriptorManager();

    VkDescriptorSet allocate_transient(DescriptorSetLayoutHandle layout);
    void reset_transient(uint32_t pool_idx);

    VkDescriptorSet allocate_persistent(DescriptorSetLayoutHandle layout);
    void free_persistent(VkDescriptorSet set);

    VkDescriptorSet allocate_bindless(DescriptorSetLayoutHandle layout, uint32_t variable_count);
    void free_bindless(VkDescriptorSet set);

  private:
    std::vector<VkDescriptorPool> m_transient_descriptor_pools{};
    VkDescriptorPool m_persistent_descriptor_pool{VK_NULL_HANDLE};
    VkDescriptorPool m_bindless_descriptor_pool{VK_NULL_HANDLE};

    uint32_t m_current_transient_pool_idx = 0;

    std::mutex m_transient_mutex{};
    std::mutex m_persistent_mutex{};
    std::mutex m_bindless_mutex{};
};

} // namespace Mizu::Vulkan
