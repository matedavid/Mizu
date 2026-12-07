#include "asset/asset_registry.h"

#include <string>
#include <utility>

#include "base/debug/logging.h"

namespace Mizu
{

AssetRegistry::AssetRegistry(AssetRegistryDescription desc) : m_description(std::move(desc))
{
#if MIZU_DEBUG
    load_manifest();
#endif
}

void AssetRegistry::load_manifest()
{
    const std::filesystem::path path = m_description.cooked_assets_path / ASSET_MANIFEST_FILENAME;

    std::optional<AssetManifest> manifest = AssetManifest::load(path);
    if (!manifest.has_value())
    {
        MIZU_LOG_WARNING("No valid asset manifest at {}, assets will not have debug names", path.string());
        return;
    }

    m_manifest = std::move(*manifest);

    for (const AssetManifestSource& source : m_manifest.sources)
    {
        for (const AssetManifestAsset& asset : source.assets)
        {
            const AssetEntry entry{
                .asset_type = asset.type,
                .virtual_path = asset.virtual_path,
            };

            const bool inserted = m_registry.try_emplace(asset.id, entry).second;
            if (!inserted)
            {
                MIZU_LOG_ERROR("Asset '{}' has the same id as another asset: {}", asset.virtual_path, asset.id);
            }
        }
    }
}

MeshAssetHandle AssetRegistry::get_mesh_handle(std::string_view virtual_path) const
{
    return MeshAssetHandle{get_mesh_asset_id(virtual_path)};
}

TextureAssetHandle AssetRegistry::get_texture_handle(std::string_view virtual_path) const
{
    return TextureAssetHandle{get_texture_asset_id(virtual_path)};
}

MaterialAssetHandle AssetRegistry::get_material_handle(std::string_view virtual_path) const
{
    return MaterialAssetHandle{get_material_asset_id(virtual_path)};
}

PrefabAssetHandle AssetRegistry::get_prefab_handle(std::string_view virtual_path) const
{
    return PrefabAssetHandle{get_prefab_asset_id(virtual_path)};
}

ShaderAssetHandle AssetRegistry::get_shader_declaration_asset_handle(std::string_view virtual_path) const
{
    return ShaderAssetHandle{get_shader_declaration_asset_id(virtual_path)};
}

std::optional<AssetLocation> AssetRegistry::resolve(const MeshAssetHandle& handle) const
{
    return resolve_internal<MeshAssetHandle>(handle);
}

std::optional<AssetLocation> AssetRegistry::resolve(const TextureAssetHandle& handle) const
{
    return resolve_internal<TextureAssetHandle>(handle);
}

std::optional<AssetLocation> AssetRegistry::resolve(const MaterialAssetHandle& handle) const
{
    return resolve_internal<MaterialAssetHandle>(handle);
}

std::optional<AssetLocation> AssetRegistry::resolve(const PrefabAssetHandle& handle) const
{
    return resolve_internal<PrefabAssetHandle>(handle);
}

std::optional<AssetLocation> AssetRegistry::resolve(const ShaderAssetHandle& handle, ShaderBytecodeTarget target) const
{
    if (!handle.is_valid())
    {
        MIZU_LOG_ERROR("Trying to resolve an invalid shader handle");
        return std::nullopt;
    }

    return resolve_internal(get_shader_bytecode_asset_id(handle, target));
}

template <typename HandleT>
std::optional<AssetLocation> AssetRegistry::resolve_internal(const HandleT& handle) const
{
    if (!handle.is_valid())
    {
        MIZU_LOG_ERROR("Trying to resolve an invalid asset handle");
        return std::nullopt;
    }

    return resolve_internal(handle.get_id());
}

std::optional<AssetLocation> AssetRegistry::resolve_internal(AssetHandleId handle_id) const
{
    const std::filesystem::path path = m_description.cooked_assets_path / std::to_string(handle_id);
    if (!std::filesystem::is_regular_file(path))
    {
        MIZU_LOG_ERROR(
            "Trying to resolve asset handle '{}', did not find appropriate file: {}", handle_id, path.string());
        return std::nullopt;
    }

    return AssetLocation{.path = path};
}

std::string_view AssetRegistry::get_virtual_path(const MeshAssetHandle& handle) const
{
    return get_virtual_path_internal<MeshAssetHandle, AssetType::Mesh>(handle);
}

std::string_view AssetRegistry::get_virtual_path(const TextureAssetHandle& handle) const
{
    return get_virtual_path_internal<TextureAssetHandle, AssetType::Texture>(handle);
}

std::string_view AssetRegistry::get_virtual_path(const MaterialAssetHandle& handle) const
{
    return get_virtual_path_internal<MaterialAssetHandle, AssetType::Material>(handle);
}

std::string_view AssetRegistry::get_virtual_path(const PrefabAssetHandle& handle) const
{
    return get_virtual_path_internal<PrefabAssetHandle, AssetType::Prefab>(handle);
}

std::string_view AssetRegistry::get_virtual_path(const ShaderAssetHandle& handle) const
{
    return get_virtual_path_internal<ShaderAssetHandle, AssetType::ShaderDeclaration>(handle);
}

template <typename HandleT, AssetType Type>
std::string_view AssetRegistry::get_virtual_path_internal(const HandleT& handle) const
{
    if (!handle.is_valid())
        return {};

    const auto entry_it = m_registry.find(handle.get_id());
    if (entry_it == m_registry.end())
        return {};

    const AssetEntry& entry = entry_it->second;
    if (entry.asset_type != Type)
        return {};

    return entry.virtual_path;
}

} // namespace Mizu
