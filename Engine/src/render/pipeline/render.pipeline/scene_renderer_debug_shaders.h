#pragma once

#include "render_core/rhi/shader.h"
#include "shader/shader_declaration.h"

namespace Mizu
{

class GBufferDebugVS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/gbuffer_debug.slang", ShaderType::Vertex, "vs_main");
};

class GBufferDebugFS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/gbuffer_debug.slang", ShaderType::Fragment, "fs_main");
};

class CascadedShadowDebugVS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/cascaded_shadow_debug.slang", ShaderType::Vertex, "vs_main");
};

class CascadeLimitsDebugFS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION(
        "engine:scene_renderer/cascaded_shadow_debug.slang",
        ShaderType::Fragment,
        "fs_cascade_limits");
};

class CascadedShadowAtlasDebugFS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/cascaded_shadow_debug.slang", ShaderType::Fragment, "fs_atlas");
};

} // namespace Mizu