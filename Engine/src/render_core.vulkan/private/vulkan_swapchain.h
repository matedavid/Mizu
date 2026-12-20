#pragma once

#include <memory>
#include <vector>

#include "render_core/rhi/swapchain.h"

#include "vulkan_core.h"

namespace Mizu::Vulkan
{

// Forward declarations
class VulkanFence;
class VulkanImageResource;

class VulkanSwapchain : public Swapchain
{
  public:
    VulkanSwapchain(SwapchainDescription desc);
    ~VulkanSwapchain() override;

    std::optional<SyncPoint> acquire_next_image() override;
    void present(const SyncPoint& rendering_done) override;
    std::shared_ptr<ImageResource> get_image(uint32_t idx) const override;
    uint32_t get_num_images() const override { return static_cast<uint32_t>(m_images.size()); }
    uint32_t get_current_image_idx() const override { return m_current_image_idx; }

    VkSurfaceKHR get_surface() const { return m_surface; }
    VkSwapchainKHR handle() const { return m_swapchain; }

  private:
    VkSwapchainKHR m_swapchain{VK_NULL_HANDLE};
    VkSurfaceKHR m_surface{VK_NULL_HANDLE};
    uint32_t m_current_image_idx = 0;
    bool m_needs_recreate = false;

    SwapchainDescription m_description{};

    struct SwapchainInformation
    {
        VkSurfaceCapabilitiesKHR capabilities;
        VkSurfaceFormatKHR surface_format;
        VkPresentModeKHR present_mode;
        VkExtent2D extent;
    };
    SwapchainInformation m_swapchain_info{};

    std::vector<std::shared_ptr<VulkanImageResource>> m_images;

    struct AcquireSemaphore
    {
        VkSemaphore semaphore{VK_NULL_HANDLE};
        uint64_t image_ready_value = 0;
    };
    std::vector<AcquireSemaphore> m_acquire_semaphores;
    uint32_t m_acquire_semaphore_idx = 0;

    std::vector<VkSemaphore> m_present_semaphores;

    std::unique_ptr<VulkanFence> m_image_ready_fence;
    uint64_t m_image_ready_value = 0;

    void retrieve_surface();
    void create_swapchain();
    uint32_t select_image_count() const;
    void retrieve_swapchain_images();
    void create_semaphores();
    void destroy_semaphores();

    bool recreate();
    void cleanup();

    void retrieve_swapchain_information();

    bool surface_has_extent() const;
    VkExtent2D get_window_extent() const;
    bool window_extent_changed() const;
};

} // namespace Mizu::Vulkan
