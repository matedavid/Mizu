#pragma once

#include "base/debug/logging.h"
#include "render_core/rhi/handle_pool.h"

#include "dx12_sampler_state.h"

namespace Mizu::Dx12
{

struct Dx12Resources
{
    HandlePool<Dx12SamplerState, SamplerState> samplers;

    Dx12Resources(RetireQueue& retire_queue) : samplers(retire_queue) {}

    ~Dx12Resources()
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

} // namespace Mizu::Dx12
