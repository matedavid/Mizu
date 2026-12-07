#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>

#include "asset/asset_handle.h"

namespace Mizu
{

class CookManifest
{
  public:
    CookManifest() = default;

    CookManifest(const CookManifest&) = delete;
    CookManifest& operator=(const CookManifest&) = delete;

    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;

    void record_asset(const std::string& source, AssetType type, const std::string& virtual_path);

    void touch_source(const std::string& source);
    void touch_asset(const std::string& source, AssetType type, const std::string& virtual_path);

    void finalize_run();

  private:
    struct AssetEntry
    {
        AssetType type{};
        std::string virtual_path{};
        bool touched_this_run = false;
    };

    using AssetEntryMap = std::unordered_map<AssetHandleId, AssetEntry>;

    std::unordered_map<std::string, AssetEntryMap> m_sources{};
    mutable std::mutex m_mutex{};
};

} // namespace Mizu
