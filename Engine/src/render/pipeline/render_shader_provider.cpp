#include "shader/shader_registry.h"

#include "render.pipeline/scene_renderer_debug_shaders.h"
#include "render.pipeline/scene_renderer_shaders.h"
#include "render.pipeline/scene_shaders.h"

using namespace Mizu;

class RenderShaderProvider : public IShaderProvider
{
  public:
    void register_shaders(ShaderRegistry& registry) override
    {
        registry.add_shader_mapping("engine", MIZU_ENGINE_SHADERS_PATH);

        register_scene_shaders(registry);
        register_scene_renderer_shaders(registry);
        register_scene_renderer_debug_shaders(registry);
    }

  private:
    void register_scene_shaders(ShaderRegistry& registry) const
    {
        registry.register_shader<PublishTransformsShaderCS>();

        registry.register_shader<DrawListCullAndGenerateCS>();
    }

    void register_scene_renderer_shaders(ShaderRegistry& registry) const
    {
        registry.register_shader<DepthPrepassShaderVS>();

        registry.register_shader<PbrOpaqueMaterialShaderVS>();
        registry.register_shader<PbrOpaqueMaterialShaderFS>();

        registry.register_shader<LightCullingShaderCS>();
        registry.register_shader<LightingShaderCS>();

        registry.register_shader<TonemappingVS>();
        registry.register_shader<TonemappingFS>();

        registry.register_shader<CascadedShadowMappingVS>();
    }

    void register_scene_renderer_debug_shaders(ShaderRegistry& registry) const
    {
        registry.register_shader<GBufferDebugVS>();
        registry.register_shader<GBufferDebugFS>();

        registry.register_shader<CascadedShadowDebugVS>();
        registry.register_shader<CascadeLimitsDebugFS>();
        registry.register_shader<CascadedShadowAtlasDebugFS>();

        registry.register_shader<LightCullingDebugVS>();
        registry.register_shader<LightCullingDebugFS>();
    }
};

MIZU_REGISTER_SHADER_PROVIDER(RenderShaderProvider);
