#pragma once

#include "render.pipeline/scene_renderer_shaders.h"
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

class LightCullingDebugVS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/light_culling_debug.slang", ShaderType::Vertex, "vs_main");

    static void modify_compilation_environment(
        const ShaderCompilationTarget&,
        ShaderCompilationEnvironment& environment)
    {
        environment.set_define("TILE_SIZE", LightCullingShaderCS::TILE_SIZE);
        environment.set_define("MAX_LIGHTS_PER_TILE", LightCullingShaderCS::MAX_LIGHTS_PER_TILE);
    }
};

class LightCullingDebugFS : public ShaderDeclaration
{
  public:
    IMPLEMENT_SHADER_DECLARATION("engine:scene_renderer/light_culling_debug.slang", ShaderType::Fragment, "fs_main");

    static void modify_compilation_environment(
        const ShaderCompilationTarget&,
        ShaderCompilationEnvironment& environment)
    {
        environment.set_define("TILE_SIZE", LightCullingShaderCS::TILE_SIZE);
        environment.set_define("MAX_LIGHTS_PER_TILE", LightCullingShaderCS::MAX_LIGHTS_PER_TILE);
    }
};

} // namespace Mizu