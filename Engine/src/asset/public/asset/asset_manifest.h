#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "asset/asset_handle.h"
#include "mizu_asset_module.h"

namespace Mizu
{

inline constexpr std::string_view ASSET_MANIFEST_FILENAME = "asset_manifest.db";

struct AssetManifestAsset
{
    AssetHandleId id = 0;
    AssetType type{};
    std::string virtual_path{};
};

struct AssetManifestSource
{
    std::string virtual_path{};
    std::vector<AssetManifestAsset> assets{};
};

struct AssetManifest
{
    std::vector<AssetManifestSource> sources{};

    MIZU_ASSET_API static std::optional<AssetManifest> load(const std::filesystem::path& path);
    MIZU_ASSET_API bool save(const std::filesystem::path& path) const;
};

} // namespace Mizu
