#pragma once

#include <memory>

#include "mizu_render_core_module.h"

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
};

class SamplerState
{
  public:
    virtual ~SamplerState() = default;
};

} // namespace Mizu