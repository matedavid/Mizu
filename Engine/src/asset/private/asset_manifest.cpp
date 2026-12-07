#include "asset/asset_manifest.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <system_error>
#include <type_traits>

#include "base/debug/logging.h"
#include "base/reflection/enum_traits.h"

namespace Mizu
{

namespace
{

constexpr uint32_t ASSET_MANIFEST_VERSION = 1;

class AssetManifestWriter
{
  public:
    template <typename T>
    void write_value(const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Can only write trivially copyable types");
        m_data.append(reinterpret_cast<const char*>(&value), sizeof(T));
    }

    void write_string(std::string_view value)
    {
        write_value(static_cast<uint32_t>(value.size()));
        m_data.append(value);
    }

    std::string_view get_data() const { return m_data; }

  private:
    std::string m_data{};
};

class AssetManifestReader
{
  public:
    AssetManifestReader(std::string_view data) : m_data(data) {}

    template <typename T>
    T read_value()
    {
        static_assert(std::is_trivially_copyable_v<T>, "Can only read trivially copyable types");

        T value{};
        if (!can_read(sizeof(T)))
            return value;

        memcpy(&value, m_data.data() + m_offset, sizeof(T));
        m_offset += sizeof(T);

        return value;
    }

    std::string read_string()
    {
        const uint32_t size = read_value<uint32_t>();
        if (!can_read(size))
            return {};

        std::string value{m_data.substr(m_offset, size)};
        m_offset += size;

        return value;
    }

    bool ok() const { return m_ok; }

  private:
    std::string_view m_data{};
    size_t m_offset = 0;
    bool m_ok = true;

    bool can_read(size_t size)
    {
        if (size > m_data.size() - m_offset)
            m_ok = false;

        return m_ok;
    }
};

AssetManifestSource read_manifest_source(AssetManifestReader& reader)
{
    AssetManifestSource source{};
    source.virtual_path = reader.read_string();

    const uint32_t num_assets = reader.read_value<uint32_t>();
    for (uint32_t i = 0; i < num_assets; ++i)
    {
        AssetManifestAsset asset{};
        asset.id = reader.read_value<AssetHandleId>();
        asset.type = static_cast<AssetType>(reader.read_value<uint32_t>());
        asset.virtual_path = reader.read_string();

        if (!reader.ok())
            return source;

        source.assets.push_back(std::move(asset));
    }

    return source;
}

} // namespace

std::optional<AssetManifest> AssetManifest::load(const std::filesystem::path& path)
{
    if (!std::filesystem::exists(path))
        return std::nullopt;

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
    {
        MIZU_LOG_ERROR("AssetManifest: failed to open {}", path.string());
        return std::nullopt;
    }

    std::string data(std::filesystem::file_size(path), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size())))
    {
        MIZU_LOG_ERROR("AssetManifest: failed to read {}", path.string());
        return std::nullopt;
    }

    AssetManifestReader reader{data};

    const uint32_t version = reader.read_value<uint32_t>();
    if (version != ASSET_MANIFEST_VERSION)
    {
        MIZU_LOG_WARNING(
            "AssetManifest: unsupported version in {}, expected {} but got {}",
            path.string(),
            ASSET_MANIFEST_VERSION,
            version);
        return std::nullopt;
    }

    AssetManifest manifest{};

    const uint32_t num_sources = reader.read_value<uint32_t>();
    for (uint32_t i = 0; i < num_sources; ++i)
    {
        manifest.sources.push_back(read_manifest_source(reader));

        if (!reader.ok())
            break;
    }

    if (!reader.ok())
    {
        MIZU_LOG_ERROR("AssetManifest: {} is truncated or corrupt", path.string());
        return std::nullopt;
    }

    for (const AssetManifestSource& source : manifest.sources)
    {
        for (const AssetManifestAsset& asset : source.assets)
        {
            if (!meta::enum_traits<AssetType>::contains(asset.type))
            {
                MIZU_LOG_ERROR(
                    "AssetManifest: invalid AssetType ({}) in {}", static_cast<uint32_t>(asset.type), path.string());
                return std::nullopt;
            }
        }
    }

    return manifest;
}

bool AssetManifest::save(const std::filesystem::path& path) const
{
    AssetManifestWriter writer{};

    writer.write_value(ASSET_MANIFEST_VERSION);
    writer.write_value(static_cast<uint32_t>(sources.size()));

    for (const AssetManifestSource& source : sources)
    {
        writer.write_string(source.virtual_path);

        writer.write_value(static_cast<uint32_t>(source.assets.size()));
        for (const AssetManifestAsset& asset : source.assets)
        {
            writer.write_value(asset.id);
            writer.write_value(static_cast<uint32_t>(asset.type));
            writer.write_string(asset.virtual_path);
        }
    }

    const std::filesystem::path tmp_path = path.string() + ".tmp";

    {
        std::ofstream file(tmp_path, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            MIZU_LOG_ERROR("AssetManifest: failed to open {} for writing", tmp_path.string());
            return false;
        }

        const std::string_view data = writer.get_data();
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();

        if (!file)
        {
            MIZU_LOG_ERROR("AssetManifest: failed to write {}", tmp_path.string());
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::rename(tmp_path, path, ec);
    if (ec)
    {
        MIZU_LOG_ERROR("AssetManifest: failed to finalize {}: {}", path.string(), ec.message());
        return false;
    }

    return true;
}

} // namespace Mizu
