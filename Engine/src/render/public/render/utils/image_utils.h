#pragma once

#include <span>
#include <string>

#include "render_core/rhi/image_resource.h"

#include "mizu_render_module.h"

namespace Mizu
{

namespace ImageUtils
{

// clang-format off
MIZU_RENDER_API ImageHandle create_texture2d(glm::uvec2 dimensions, ImageFormat format, std::span<uint8_t> content, std::string name = "");
MIZU_RENDER_API ImageHandle create_texture2d(const ImageDescription& desc, std::span<uint8_t> content);
// clang-format on

} // namespace ImageUtils

} // namespace Mizu