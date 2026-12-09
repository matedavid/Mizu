#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include <slang-com-ptr.h>
#include <slang.h>

#include "base/containers/inplace_vector.h"
#include "base/platform/platform.h"
#include "base/reflection/enum_traits.h"
#include "render_core/definitions/shader_types.h"
#include "render_core/rhi/shader.h"

#include "mizu_shader_module.h"
#include "shader/shader_reflection.h"

namespace Mizu
{

struct ShaderCompilationDefine
{
    std::string_view define;
    uint32_t value;
    bool is_permutation_value;
};

class MIZU_SHADER_API ShaderCompilationEnvironment
{
  public:
    void set_define(std::string_view define, uint32_t value);

    std::span<const ShaderCompilationDefine> get_defines() const { return std::span(m_permutation_values); }

    std::string get_shader_filename_string() const;

    size_t get_hash() const;

  private:
    std::vector<ShaderCompilationDefine> m_permutation_values{};

    void set_permutation_define(std::string_view define, uint32_t value);

    friend struct ShaderPermutation;
};

struct ShaderCompilationTarget
{
    ShaderBytecodeTarget target;
    Platform platform;
};

using ShaderBytecodeTargetsArray = inplace_vector<ShaderBytecodeTarget, meta::enum_count_v<ShaderBytecodeTarget>>;

MIZU_SHADER_API ShaderBytecodeTargetsArray get_enabled_bytecode_targets();
MIZU_SHADER_API void set_target_defines(
    const ShaderCompilationTarget& target,
    ShaderCompilationEnvironment& environment);

struct ShaderCompilerDescription
{
    ShaderBytecodeTarget target;
    std::span<const std::string> include_paths;
    std::span<const ShaderCompilationDefine> defines;
};

struct ShaderCompilerResult
{
    bool success = false;

    std::vector<uint8_t> bytecode{};
    ShaderReflection reflection{};

    std::string diagnostics{};
};

class MIZU_SHADER_API ShaderCompiler
{
  public:
    ShaderCompiler(ShaderCompilerDescription desc);

    ShaderCompilerResult compile(
        std::string_view path,
        std::string_view content,
        std::string_view entry_point,
        ShaderType type);
    bool get_include_dependencies(
        std::string_view path,
        std::string_view content,
        std::vector<std::string>& out_dependencies) const;

  private:
    ShaderCompilerDescription m_desc{};

    Slang::ComPtr<slang::IGlobalSession> m_global_session{};
    Slang::ComPtr<slang::ISession> m_session{};

    void create_session();
    Slang::ComPtr<slang::IModule> load_module(
        std::string_view path,
        std::string_view content,
        Slang::ComPtr<slang::IBlob>& diagnostics) const;
    static bool check_error(SlangResult result, Slang::ComPtr<slang::IBlob>& diagnostics, std::string& out_diagnostics);

    void get_reflection_info(
        const Slang::ComPtr<slang::IComponentType>& program,
        uint32_t target_idx,
        uint32_t entry_point_idx,
        const std::unordered_set<std::string>& push_constant_resources,
        ShaderReflection& out_reflection) const;
    void get_push_constant_reflection_info(
        const Slang::ComPtr<slang::IComponentType>& program,
        std::unordered_set<std::string>& push_constant_resources) const;
    static void get_spirv_push_constant_reflection_info(
        const Slang::ComPtr<slang::IBlob>& bytecode,
        std::unordered_set<std::string>& push_constant_resources);
    ShaderPrimitive get_primitive_reflection(slang::VariableLayoutReflection* layout) const;
    ShaderPrimitiveType get_primitive_type_reflection(slang::TypeLayoutReflection* layout) const;
};

} // namespace Mizu
