#pragma once

#include <memory>
#include <unordered_map>

#include "render_core/rhi/sampler_state.h"

#include "mizu_render_module.h"

namespace Mizu
{

class MIZU_RENDER_API SamplerStateCache
{
  public:
    SamplerStateCache() = default;

    static SamplerStateCache& get();
    void reset();

    std::shared_ptr<SamplerState> get_sampler_state(const SamplerStateDescription& options);

  private:
    struct DescriptionHasher
    {
        size_t operator()(const SamplerStateDescription& desc) const { return desc.hash(); }
    };

    std::unordered_map<SamplerStateDescription, std::shared_ptr<SamplerState>, DescriptionHasher> m_cache;
};

MIZU_RENDER_API std::shared_ptr<SamplerState> get_sampler_state(const SamplerStateDescription& desc);

} // namespace Mizu