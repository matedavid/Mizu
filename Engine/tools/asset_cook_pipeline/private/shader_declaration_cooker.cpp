#include "shader_declaration_cooker.h"

#include <string>

#include "asset/asset_metadata.h"
#include "base/debug/assert.h"
#include "base/debug/profiling.h"
#include "base/io/filesystem.h"
#include "base/utils/hash.h"
#include "shader/shader_asset.h"
#include "shader/shader_compiler.h"

namespace Mizu
{

static std::string_view get_shader_define_for_target_bytecode(ShaderBytecodeTarget target)
{
    switch (target)
    {
    case ShaderBytecodeTarget::Dxil:
        return "MIZU_TARGET_DXIL";
    case ShaderBytecodeTarget::Spirv:
        return "MIZU_TARGET_SPIRV";
    }
}

static std::string_view get_shader_define_for_platform(Platform platform)
{
    switch (platform)
    {
    case Platform::Windows:
        return "MIZU_PLATFORM_WINDOWS";
    case Platform::Linux:
        return "MIZU_PLATFORM_LINUX";
    }
}

static std::optional<AssetMount> get_shader_declaration_asset_mount(
    std::string_view virtual_path,
    const ShaderMappingTable& table)
{
    const size_t pos = virtual_path.find(":");

    if (pos == std::string_view::npos)
        return std::nullopt;

    const std::string_view mount_name = virtual_path.substr(0, pos);

    const auto& mapping_table = table.get_mapping_map();

    const auto it = mapping_table.find(std::string{mount_name});
    if (it != mapping_table.end())
    {
        return AssetMount{
            .path = it->second,
            .name = std::string{mount_name},
        };
    }

    return std::nullopt;
}

//
// ShaderDeclarationImporter
//

bool ShaderDeclarationRequestSource::init(const CookContext&)
{
    const ShaderProviderRegistry& provider_registry = ShaderProviderRegistry::get();

    for (IShaderProvider* const provider : provider_registry.get_shader_providers())
    {
        provider->register_shaders(m_registry);
    }

    for (const auto& [_, destination] : m_registry.get_shader_mapping_table().get_mapping_map())
    {
        m_include_paths.push_back(destination);
    }

    // Always add the common shader include path
    m_include_paths.push_back(MIZU_ENGINE_SHADERS_PATH);

    m_shader_metadata = m_registry.get_shader_metadata_list();
    m_shader_cursor = 0;

    return true;
}

EnumerateResult ShaderDeclarationRequestSource::enumerate_n(
    uint32_t number,
    const CookContext&,
    std::vector<ImportRequest>& outputs)
{
    uint32_t num_enumerated = 0;

    while (num_enumerated < number && m_shader_cursor < m_shader_metadata.size())
    {
        const ShaderDeclarationMetadata& metadata = m_shader_metadata[m_shader_cursor++];

        const ShaderMappingTable& mapping_table = m_registry.get_shader_mapping_table();
        const std::optional<std::filesystem::path> path = mapping_table.resolve(metadata.virtual_path);

        if (!path.has_value())
        {
            MIZU_ASSERT(false, "Failed to resolve path for shader metadata: {}", metadata.virtual_path);
            continue;
        }

        const std::optional<AssetMount> asset_mount =
            get_shader_declaration_asset_mount(metadata.virtual_path, mapping_table);

        if (!asset_mount.has_value())
        {
            MIZU_ASSERT(false, "Failed to resolve asset mount for shader metadata: {}", metadata.virtual_path);
            continue;
        }

        outputs.push_back({
            .extension = ".slang",
            .path = *path,
            .virtual_path = std::string{metadata.virtual_path},
            .asset_mount = *asset_mount,
            .payload =
                ShaderDeclarationImportPayload{
                    .metadata = metadata,
                    .include_paths = m_include_paths,
                },
        });

        num_enumerated += 1;
    }

    return EnumerateResult{
        .count = num_enumerated,
        .exhausted = m_shader_cursor >= m_shader_metadata.size(),
    };
}

//
// ShaderDeclarationImporter
//

static constexpr uint32_t SHADER_DECLARATION_VERSION = 1;

std::span<const std::string_view> ShaderDeclarationImporter::extensions() const
{
    static constexpr std::string_view extensions[]{
        ".slang",
    };

    return extensions;
}

uint32_t ShaderDeclarationImporter::version() const
{
    return SHADER_DECLARATION_VERSION;
}

bool ShaderDeclarationImporter::should_import(const ImportRequest&, const TimestampDb&) const
{
    // Can't decide if something should be imported here because, for example, a permutation could change the included
    // files. Relegating filtering to cooker.
    return true;
}

void ShaderDeclarationImporter::import(
    const ImportRequest& request,
    const CookContext&,
    std::vector<CookRequest>& outputs)
{
    MIZU_PROFILE_SCOPED;

    const ShaderDeclarationImportPayload* payload = request.payload.get_if<ShaderDeclarationImportPayload>();
    if (payload == nullptr)
    {
        MIZU_ASSERT(false, "Wrong payload type");
        return;
    }

    ShaderCompilationTarget compilation_target{};
#if MIZU_PLATFORM_WINDOWS
    compilation_target.platform = Platform::Windows;
#elif MIZU_PLATFORM_UNIX
    compilation_target.platform = Platform::Linux;
#else
#error Unspecified platform
#endif

    meta::enum_array<ShaderBytecodeTarget, bool> enabled_bytecode_targets{};
#if MIZU_RENDER_CORE_DX12_ENABLED
    enabled_bytecode_targets[ShaderBytecodeTarget::Dxil] = true;
#endif
#if MIZU_RENDER_CORE_VULKAN_ENABLED
    enabled_bytecode_targets[ShaderBytecodeTarget::Spirv] = true;
#endif

    const ShaderDeclarationMetadata& metadata = payload->metadata;

    std::vector<ShaderCompilationEnvironment> environments{};
    metadata.generate_all_permutation_combinations_func(environments);

    for (const ShaderBytecodeTarget target : meta::enum_traits<ShaderBytecodeTarget>::values)
    {
        for (ShaderCompilationEnvironment environment : environments)
        {
            if (!enabled_bytecode_targets[target])
                continue;

            compilation_target.target = target;
            metadata.modify_compilation_environment_func(compilation_target, environment);

            environment.set_define(get_shader_define_for_target_bytecode(compilation_target.target), 1);
            environment.set_define(get_shader_define_for_platform(compilation_target.platform), 1);

            const std::string permutation_virtual_path = get_shader_declaration_virtual_path(
                metadata.virtual_path, metadata.entry_point, metadata.type, environment);

            outputs.push_back({
                .asset_type = AssetType::ShaderDeclaration,
                .virtual_path = permutation_virtual_path,
                .asset_mount = request.asset_mount,
                .payload =
                    ShaderDeclarationCookPayload{
                        .path = request.path,
                        .entry_point = metadata.entry_point,
                        .shader_type = metadata.type,
                        .bytecode_target = target,
                        .environment = environment,
                        .include_paths = payload->include_paths,
                    },
            });
        }
    }
}

//
// ShaderDeclarationCooker
//

static size_t get_shader_declaration_cooker_asset_id(std::string_view virtual_path, ShaderBytecodeTarget target)
{
    const ShaderAssetHandle handle = get_shader_declaration_asset_id(virtual_path);
    return get_shader_bytecode_asset_id(handle, target);
}

bool ShaderDeclarationCooker::should_cook(const CookRequest& request, const TimestampDb& timestamp_db) const
{
    const ShaderDeclarationCookPayload* payload = request.payload.get_if<ShaderDeclarationCookPayload>();
    if (payload == nullptr)
    {
        MIZU_ASSERT(false, "Wrong payload type");
        return false;
    }

    const std::string content = Filesystem::read_file_string(payload->path);
    const std::string full_content = payload->environment.get_shader_defines() + content;

    const ShaderCompilerDescription shader_compiler_desc{
        .target = payload->bytecode_target,
        .include_paths = payload->include_paths,
    };

    ShaderCompiler compiler{shader_compiler_desc};

    std::vector<std::string> includes{};
    compiler.get_include_dependencies(full_content, payload->entry_point, includes);

    for (const std::string& include : includes)
    {
        const std::filesystem::path include_path{include};
        if (!std::filesystem::exists(include_path))
            continue;

        const size_t include_asset_id =
            get_shader_declaration_cooker_asset_id(include_path.string(), payload->bytecode_target);
        if (timestamp_should_import(include_asset_id, include_path, SHADER_DECLARATION_VERSION, timestamp_db))
            return true;
    }

    // We first need to check for dependencies because a change in an include file will not result in a change of the
    // actual shader file.

    const size_t asset_id = get_shader_declaration_cooker_asset_id(request.virtual_path, payload->bytecode_target);
    return timestamp_should_import(asset_id, payload->path, SHADER_DECLARATION_VERSION, timestamp_db);
}

void ShaderDeclarationCooker::cook(
    const CookRequest& request,
    const CookContext& context,
    std::vector<SinkRequest>& outputs)
{
    MIZU_PROFILE_SCOPED;

    const ShaderDeclarationCookPayload* payload = request.payload.get_if<ShaderDeclarationCookPayload>();
    if (payload == nullptr)
    {
        MIZU_ASSERT(false, "Wrong payload type");
        return;
    }

    const std::string content = Filesystem::read_file_string(payload->path);
    const std::string full_content = payload->environment.get_shader_defines() + content;

    const ShaderCompilerDescription shader_compiler_desc{
        .target = payload->bytecode_target,
        .include_paths = payload->include_paths,
    };

    ShaderCompiler compiler{shader_compiler_desc};

    record_timestamps(*payload, full_content, request.virtual_path, compiler, context.timestamp_db);

    const ShaderCompilerResult result = compiler.compile(full_content, payload->entry_point, payload->shader_type);
    if (!result.success)
        return;

    ShaderAssetMetadata metadata{};
    metadata.shader_type = payload->shader_type;
    metadata.set_entry_point(payload->entry_point);

    metadata.bytecode_size = result.bytecode.size();
    metadata.reflection_size = result.reflection.size();
    metadata.bytecode_offset = 0;
    metadata.reflection_offset = metadata.bytecode_size;

    const uint64_t total_size =
        shader_serialized_metadata_size(metadata) + metadata.bytecode_size + metadata.reflection_size;

    std::span<uint8_t> data = context.allocator.allocate(total_size);
    MIZU_ASSERT(data.size() == total_size, "Failed to allocated data for ShaderDeclaration");

    const size_t data_offset = shader_serialize_metadata(metadata, data);

    const size_t bytecode_offset = data_offset + metadata.bytecode_offset;
    const size_t reflection_offset = data_offset + metadata.reflection_offset;

    memcpy(data.data() + bytecode_offset, result.bytecode.data(), metadata.bytecode_size);
    memcpy(data.data() + reflection_offset, result.reflection.data(), metadata.reflection_size);

    const std::string filename =
        std::to_string(get_shader_declaration_cooker_asset_id(request.virtual_path, payload->bytecode_target));
    outputs.push_back({
        .filename = filename,
        .data = data,
    });
}

void ShaderDeclarationCooker::record_timestamps(
    const ShaderDeclarationCookPayload& payload,
    std::string_view full_content,
    std::string_view virtual_path,
    const ShaderCompiler& compiler,
    TimestampDb& timestamp_db)
{
    const size_t asset_id = get_shader_declaration_cooker_asset_id(virtual_path, payload.bytecode_target);
    timestamp_record(asset_id, payload.path, SHADER_DECLARATION_VERSION, timestamp_db);

    std::vector<std::string> includes{};
    compiler.get_include_dependencies(full_content, payload.entry_point, includes);

    for (const std::string& include : includes)
    {
        const std::filesystem::path include_path{include};
        if (!std::filesystem::exists(include_path))
            continue;

        const size_t include_asset_id =
            get_shader_declaration_cooker_asset_id(include_path.string(), payload.bytecode_target);
        timestamp_record(include_asset_id, include_path, SHADER_DECLARATION_VERSION, timestamp_db);
    }
}

} // namespace Mizu