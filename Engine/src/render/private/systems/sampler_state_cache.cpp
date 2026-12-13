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

std::shared_ptr<SamplerState> SamplerStateCache::get_sampler_state(const SamplerStateDescription& options)
{
    const auto it = m_cache.find(options);
    if (it != m_cache.end())
    {
        return it->second;
    }

    const auto sampler = g_render_device->create_sampler_state(options);
    return m_cache.insert({options, sampler}).first->second;
}

std::shared_ptr<SamplerState> get_sampler_state(const SamplerStateDescription& desc)
{
    return SamplerStateCache::get().get_sampler_state(desc);
}

} // namespace Mizu