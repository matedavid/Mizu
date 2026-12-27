#include "render/systems/sampler_state_cache.h"

#include "render_core/rhi/sampler_state.h"

#include "render/runtime/renderer.h"

namespace Mizu
{

SamplerStateCache& SamplerStateCache::get()
{
    static SamplerStateCache instance;
    return instance;
}

void SamplerStateCache::reset()
{
    m_cache.clear();
}

SamplerHandle SamplerStateCache::get_sampler_state(const SamplerStateDescription& options)
{
    const auto it = m_cache.find(options);
    if (it != m_cache.end())
    {
        return it->second;
    }

    const SamplerHandle sampler = g_render_device->create_sampler(options);
    m_cache.emplace(options, sampler);

    return sampler;
}

SamplerHandle get_sampler_state(const SamplerStateDescription& desc)
{
    return SamplerStateCache::get().get_sampler_state(desc);
}

} // namespace Mizu