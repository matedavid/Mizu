#pragma once

#include <string_view>
#include <unordered_map>

#include "asset/asset_handle.h"
#include "render_core/rhi/shader.h"
#include "shader/shader_compiler.h"
#include "shader/shader_declaration.h"

#include "mizu_render_module.h"

namespace Mizu
{

// Forward declarations
enum class GraphicsApi;

class MIZU_RENDER_API ShaderManager
{
  public:
    ShaderManager() = default;

    ShaderManager(const ShaderManager&) = delete;
    ShaderManager& operator=(const ShaderManager&) = delete;

    ShaderManager(ShaderManager&&) = default;
    ShaderManager& operator=(ShaderManager&&) = default;

    static ShaderManager& get();
    void reset();

    ShaderHandle get_shader(ShaderAssetHandle handle);
    const ShaderReflection* get_reflection(ShaderAssetHandle handle);

  private:
    std::unordered_map<ShaderAssetHandle, UniqueHandle<Shader>> m_shader_cache{};
    std::unordered_map<ShaderAssetHandle, ShaderReflection> m_reflection_cache{};

    bool load_shader_and_reflection(ShaderAssetHandle handle, ShaderBytecodeTarget target);
};

MIZU_RENDER_API ShaderHandle get_shader(const ShaderDeclaration& declaration);
MIZU_RENDER_API ShaderHandle get_shader(const ShaderInstance& instance);
MIZU_RENDER_API ShaderHandle get_shader(
    std::string_view virtual_path,
    std::string_view entry_point,
    ShaderType type,
    const ShaderCompilationEnvironment& environment);
MIZU_RENDER_API ShaderHandle get_shader(ShaderAssetHandle handle);

MIZU_RENDER_API const ShaderReflection* get_shader_reflection(const ShaderDeclaration& declaration);
MIZU_RENDER_API const ShaderReflection* get_shader_reflection(const ShaderInstance& instance);
MIZU_RENDER_API const ShaderReflection* get_shader_reflection(
    std::string_view virtual_path,
    std::string_view entry_point,
    ShaderType type,
    const ShaderCompilationEnvironment& environment);
MIZU_RENDER_API const ShaderReflection* get_shader_reflection(ShaderAssetHandle handle);

} // namespace Mizu