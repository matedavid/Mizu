#pragma once

#include <span>
#include <string>

#include "base/utils/enum_utils.h"

#include "mizu_render_core_module.h"
#include "render_core/rhi/handle.h"

namespace Mizu
{

using ShaderTypeBitsType = uint8_t;

// clang-format off
enum class ShaderType : ShaderTypeBitsType
{
    Vertex   = (1 << 0),
    Fragment = (1 << 1),
    Compute  = (1 << 2),

    RtxRaygen        = (1 << 3),
    RtxAnyHit        = (1 << 4),
    RtxClosestHit    = (1 << 5),
    RtxMiss          = (1 << 6),
    RtxIntersection  = (1 << 7),
};
// clang-format on

IMPLEMENT_ENUM_FLAGS_FUNCTIONS(ShaderType, ShaderTypeBitsType)
MIZU_META_ENUM_FLAGS(ShaderType);

struct ShaderDescription
{
    std::span<const uint8_t> bytecode;
    std::string entry_point;
    ShaderType type;
};

class MIZU_RENDER_CORE_API Shader
{
  public:
    virtual ~Shader() = default;

    virtual const std::string& get_entry_point() const = 0;
    virtual ShaderType get_type() const = 0;
};

using ShaderHandle = Handle<Shader>;

} // namespace Mizu