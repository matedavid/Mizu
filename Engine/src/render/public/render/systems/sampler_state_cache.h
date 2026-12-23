#pragma once

#include <unordered_map>

#include "render_core/rhi/sampler_state.h"

#include "mizu_render_module.h"

namespace Mizu
{

class MIZU_RENDER_API SamplerStateCache
{
  public:
    SamplerStateCache() = default;

    SamplerStateCache(const SamplerStateCache&) = delete;
    SamplerStateCache& operator=(const SamplerStateCache&) = delete;

    static SamplerStateCache& get();
    void reset();

    SamplerHandle get_sampler_state(const SamplerStateDescription& options);

  private:
    struct DescriptionHasher
    {
        size_t operator()(const SamplerStateDescription& desc) const { return desc.hash(); }
    };

    std::unordered_map<SamplerStateDescription, UniqueHandle<SamplerState>, DescriptionHasher> m_cache;
};

MIZU_RENDER_API SamplerHandle get_sampler_state(const SamplerStateDescription& desc);

} // namespace Mizu