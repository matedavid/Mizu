#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <unordered_map>

#include "asset/asset.h"
#include "asset/asset_handle.h"
#include "asset/asset_manifest.h"
#include "mizu_asset_module.h"

namespace Mizu
{

struct AssetLocation
{
    std::filesystem::path path{};
};

struct AssetRegistryDescription
{
    std::filesystem::path cooked_assets_path{};
};

class MIZU_ASSET_API AssetRegistry
{
  public:
    AssetRegistry(AssetRegistryDescription desc);

    MeshAssetHandle get_mesh_handle(std::string_view virtual_path) const;
    TextureAssetHandle get_texture_handle(std::string_view virtual_path) const;
    MaterialAssetHandle get_material_handle(std::string_view virtual_path) const;
    PrefabAssetHandle get_prefab_handle(std::string_view virtual_path) const;
    ShaderAssetHandle get_shader_declaration_asset_handle(std::string_view virtual_path) const;

    std::optional<AssetLocation> resolve(const MeshAssetHandle& handle) const;
    std::optional<AssetLocation> resolve(const TextureAssetHandle& handle) const;
    std::optional<AssetLocation> resolve(const MaterialAssetHandle& handle) const;
    std::optional<AssetLocation> resolve(const PrefabAssetHandle& handle) const;
    std::optional<AssetLocation> resolve(const ShaderAssetHandle& handle, ShaderBytecodeTarget target) const;

    std::string_view get_virtual_path(const MeshAssetHandle& handle) const;
    std::string_view get_virtual_path(const TextureAssetHandle& handle) const;
    std::string_view get_virtual_path(const MaterialAssetHandle& handle) const;
    std::string_view get_virtual_path(const PrefabAssetHandle& handle) const;
    std::string_view get_virtual_path(const ShaderAssetHandle& handle) const;

    const AssetManifest& get_manifest() const { return m_manifest; }

  private:
    struct AssetEntry
    {
        AssetType asset_type;
        std::string_view virtual_path;
    };

    AssetRegistryDescription m_description{};
    AssetManifest m_manifest{};

    std::unordered_map<AssetHandleId, AssetEntry> m_registry{};

    void load_manifest();

    template <typename HandleT>
    std::optional<AssetLocation> resolve_internal(const HandleT& handle) const;
    std::optional<AssetLocation> resolve_internal(AssetHandleId handle_id) const;

    template <typename HandleT, AssetType Type>
    std::string_view get_virtual_path_internal(const HandleT& handle) const;
};

} // namespace Mizu
