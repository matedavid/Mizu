#pragma once

#include "base/debug/logging.h"
#include "render_core/rhi/handle_pool.h"

#include "vulkan_sampler_state.h"

namespace Mizu::Vulkan
{

struct VulkanResources
{
    HandlePool<VulkanSamplerState, SamplerState> samplers;

    VulkanResources(RetireQueue& retire_queue) : samplers(retire_queue) {}

    ~VulkanResources()
    {
#define REPORT_LIVE_HANDLES(name)                                                                       \
    do                                                                                                  \
    {                                                                                                   \
        const uint32_t live_count = name.get_live_count();                                              \
        if (live_count != 0)                                                                            \
            MIZU_LOG_ERROR("{} " #name " were not destroyed before destroying the device", live_count); \
    } while (false)

        REPORT_LIVE_HANDLES(samplers);

#undef REPORT_LIVE_HANDLES
    }
};

} // namespace Mizu::Vulkan
