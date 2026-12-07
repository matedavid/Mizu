#include "cook_manifest.h"

#include <optional>
#include <ranges>
#include <utility>

#include "asset/asset.h"
#include "asset/asset_manifest.h"

namespace Mizu
{

bool CookManifest::load(const std::filesystem::path& path)
{
    std::optional<AssetManifest> manifest = AssetManifest::load(path);
    if (!manifest.has_value())
        return false;

    std::lock_guard lock(m_mutex);

    m_sources.clear();

    for (AssetManifestSource& source : manifest->sources)
    {
        AssetEntryMap& assets = m_sources[source.virtual_path];

        for (AssetManifestAsset& asset : source.assets)
        {
            assets[asset.id] = AssetEntry{
                .type = asset.type,
                .virtual_path = std::move(asset.virtual_path),
            };
        }
    }

    return true;
}

bool CookManifest::save(const std::filesystem::path& path) const
{
    AssetManifest manifest{};

    {
        std::lock_guard lock(m_mutex);

        manifest.sources.reserve(m_sources.size());

        for (const auto& [source_virtual_path, assets] : m_sources)
        {
            AssetManifestSource source{.virtual_path = source_virtual_path};
            source.assets.reserve(assets.size());

            for (const auto& [id, asset] : assets)
            {
                source.assets.push_back({
                    .id = id,
                    .type = asset.type,
                    .virtual_path = asset.virtual_path,
                });
            }

            manifest.sources.push_back(std::move(source));
        }
    }

    return manifest.save(path);
}

void CookManifest::record_asset(const std::string& source, AssetType type, const std::string& virtual_path)
{
    const AssetHandleId id = get_asset_id(virtual_path, type);

    std::lock_guard lock(m_mutex);

    m_sources[source][id] = AssetEntry{
        .type = type,
        .virtual_path = virtual_path,
        .touched_this_run = true,
    };
}

void CookManifest::touch_source(const std::string& source)
{
    std::lock_guard lock(m_mutex);

    const auto it = m_sources.find(source);
    if (it == m_sources.end())
        return;

    for (AssetEntry& asset : it->second | std::views::values)
    {
        asset.touched_this_run = true;
    }
}

void CookManifest::touch_asset(const std::string& source, AssetType type, const std::string& virtual_path)
{
    const AssetHandleId id = get_asset_id(virtual_path, type);

    std::lock_guard lock(m_mutex);

    const auto source_it = m_sources.find(source);
    if (source_it == m_sources.end())
        return;

    const auto asset_it = source_it->second.find(id);
    if (asset_it == source_it->second.end())
        return;

    asset_it->second.touched_this_run = true;
}

void CookManifest::finalize_run()
{
    std::lock_guard lock(m_mutex);

    for (AssetEntryMap& assets : m_sources | std::views::values)
    {
        std::erase_if(assets, [](const auto& asset) { return !asset.second.touched_this_run; });
    }

    std::erase_if(m_sources, [](const auto& source) { return source.second.empty(); });
}

} // namespace Mizu
