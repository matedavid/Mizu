#pragma once

#include "base/utils/hash.h"

#include "render_core/rhi/handle.h"

namespace Mizu
{

enum class ImageFilter
{
    Nearest,
    Linear,
};

enum class ImageAddressMode
{
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder,
};

enum class BorderColor
{
    FloatTransparentBlack,
    IntTransparentBlack,
    FloatOpaqueBlack,
    IntOpaqueBlack,
    FloatOpaqueWhite,
    IntOpaqueWhite,
};

inline constexpr float SAMPLER_LOD_NO_CLAMP = 1000.0f;

struct SamplerStateDescription
{
    ImageFilter minification_filter = ImageFilter::Linear;
    ImageFilter magnification_filter = ImageFilter::Linear;

    ImageAddressMode address_mode_u = ImageAddressMode::Repeat;
    ImageAddressMode address_mode_v = ImageAddressMode::Repeat;
    ImageAddressMode address_mode_w = ImageAddressMode::Repeat;

    float min_lod = 0.0f;
    float max_lod = SAMPLER_LOD_NO_CLAMP;

    BorderColor border_color = BorderColor::FloatTransparentBlack;

    bool operator==(const SamplerStateDescription&) const = default;
    size_t hash() const
    {
        return hash_compute(
            minification_filter,
            magnification_filter,
            address_mode_u,
            address_mode_v,
            address_mode_w,
            min_lod,
            max_lod,
            border_color);
    }
};

class SamplerState
{
  public:
    virtual ~SamplerState() = default;

    virtual const SamplerStateDescription& get_description() const = 0;
};

using SamplerHandle = Handle<SamplerState>;

} // namespace Mizu
