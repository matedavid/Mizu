#pragma once

#include <filesystem>
#include <glm/glm.hpp>
#include <span>
#include <string>
#include <string_view>

#include "base/containers/inplace_vector.h"
#include "base/debug/assert.h"
#include "base/debug/logging.h"
#include "base/utils/hash.h"
#include "render_core/definitions/shader_types.h"

#include "asset/asset_handle.h"
#include "mizu_asset_module.h"

namespace Mizu
{

struct AssetMount
{
    std::filesystem::path path;
    std::string name;
};

constexpr size_t MAX_NUM_ASSET_MOUNTS = 5;

class AssetMountTable
{
  public:
    void add_asset_mount(AssetMount mount)
    {
        if (get_asset_mount_opt(mount.name) != nullptr)
        {
            MIZU_LOG_WARNING("Asset mount with name {} already exists", mount.name);
            return;
        }

        m_asset_mounts.push_back(mount);
    }

    AssetMount get_asset_mount(std::string_view name)
    {
        const AssetMount* mount = get_asset_mount_opt(name);
        if (mount == nullptr)
        {
            MIZU_ASSERT(false, "Asset mount with name {} does not exist", name);
            return {};
        }

        return *mount;
    }

    std::span<const AssetMount> get_asset_mounts() const { return m_asset_mounts; }

  private:
    inplace_vector<AssetMount, MAX_NUM_ASSET_MOUNTS> m_asset_mounts{};

    AssetMount* get_asset_mount_opt(std::string_view name)
    {
        for (AssetMount& mount : m_asset_mounts)
        {
            if (mount.name == name)
                return &mount;
        }

        return nullptr;
    }
};

struct MeshAssetVertex
{
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;
};

inline AssetHandleId get_asset_id(std::string_view virtual_path, AssetType type)
{
    return hash_compute(virtual_path, type);
}

#define MIZU_DEFINE_GET_ASSET_ID_FUNC(name, type)                             \
    inline AssetHandleId get_##name##_asset_id(std::string_view virtual_path) \
    {                                                                         \
        return get_asset_id(virtual_path, type);                              \
    }

MIZU_DEFINE_GET_ASSET_ID_FUNC(mesh, AssetType::Mesh);
MIZU_DEFINE_GET_ASSET_ID_FUNC(texture, AssetType::Texture);
MIZU_DEFINE_GET_ASSET_ID_FUNC(material, AssetType::Material);
MIZU_DEFINE_GET_ASSET_ID_FUNC(prefab, AssetType::Prefab);
MIZU_DEFINE_GET_ASSET_ID_FUNC(shader_declaration, AssetType::ShaderDeclaration);
MIZU_DEFINE_GET_ASSET_ID_FUNC(shader_graph, AssetType::ShaderGraph);

inline AssetHandleId get_shader_bytecode_asset_id(ShaderAssetHandle handle, ShaderBytecodeTarget target)
{
    return hash_compute(handle.get_id(), target);
}

#undef MIZU_DEFINE_GET_ASSET_ID

} // namespace Mizu