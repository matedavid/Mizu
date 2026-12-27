#include "assimp_importer.h"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <exception>
#include <format>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>

#include "base/debug/assert.h"
#include "base/debug/profiling.h"
#include "base/utils/hash.h"

#include "material_cooker.h"
#include "mesh_cooker.h"
#include "prefab_cooker.h"

namespace Mizu
{

std::span<const std::string_view> AssimpImporter::extensions() const
{
    static constexpr std::string_view extensions[]{
        ".gltf",
    };

    return extensions;
}

uint32_t AssimpImporter::version() const
{
    return 8;
}

bool AssimpImporter::should_import(const ImportRequest& request, const TimestampDb& timestamp_db) const
{
    const size_t id = hash_compute(request.virtual_path);
    return timestamp_should_import(id, request.path, version(), timestamp_db);
}

static std::string get_subasset_virtual_path(
    std::string_view asset_virtual_path,
    std::string_view subasset_name,
    std::string_view default_name)
{
    return std::format("{}#{}", asset_virtual_path, !subasset_name.empty() ? subasset_name : default_name);
}

struct NodeMesh
{
    uint32_t mesh_index;
    uint32_t node_index;
};

static PrefabNode create_prefab_node(const aiNode* node, uint32_t parent, const CookContext& context)
{
    aiVector3D scale, translation;
    aiQuaternion rotation;
    node->mTransformation.Decompose(scale, rotation, translation);

    aiMatrix4x4 translation_matrix, scale_matrix;
    aiMatrix4x4::Translation(translation, translation_matrix);
    aiMatrix4x4::Scaling(scale, scale_matrix);

    const aiMatrix4x4 recomposed = translation_matrix * aiMatrix4x4{rotation.GetMatrix()} * scale_matrix;
    if (!recomposed.Equal(node->mTransformation, 1e-3f))
    {
        context.reporter.warning(
            "Node '{}' can't be represented with only translation, rotation and scale", node->mName.C_Str());
    }

    return PrefabNode{
        .parent = parent,
        .translation = {translation.x, translation.y, translation.z},
        .rotation = glm::normalize(glm::quat{rotation.w, rotation.x, rotation.y, rotation.z}),
        .scale = {scale.x, scale.y, scale.z},
    };
}

static bool collect_nodes(
    const aiNode* node,
    uint32_t parent,
    const CookContext& context,
    std::vector<PrefabNode>& nodes,
    std::vector<NodeMesh>& node_meshes)
{
    const uint32_t node_index = static_cast<uint32_t>(nodes.size());
    nodes.push_back(create_prefab_node(node, parent, context));

    for (uint32_t i = 0; i < node->mNumMeshes; ++i)
    {
        node_meshes.push_back({.mesh_index = node->mMeshes[i], .node_index = node_index});
    }

    bool has_meshes = node->mNumMeshes > 0;
    for (uint32_t i = 0; i < node->mNumChildren; ++i)
    {
        has_meshes |= collect_nodes(node->mChildren[i], node_index, context, nodes, node_meshes);
    }

    if (!has_meshes)
    {
        nodes.pop_back();
    }

    return has_meshes;
}

bool AssimpImporter::import(const ImportRequest& request, const CookContext& context, std::vector<CookRequest>& outputs)
{
    MIZU_PROFILE_SCOPED;

    constexpr uint32_t ASSIMP_IMPORT_FLAGS = aiProcess_Triangulate | aiProcess_CalcTangentSpace
                                             | aiProcess_OptimizeMeshes | aiProcess_OptimizeGraph
                                             | (uint32_t)aiProcess_GenBoundingBoxes;

    // Keep as shared_ptr because scenes and data created from it are deallocated with importer.
    std::shared_ptr<Assimp::Importer> importer = std::make_shared<Assimp::Importer>();

    const aiScene* scene = nullptr;
    try
    {
        scene = importer->ReadFile(request.path.string(), ASSIMP_IMPORT_FLAGS);
    }
    catch (const std::exception&)
    {
        // TODO: Temporarily don't report error because can't really control error reasons with gltf-samples scenes.
        // context.reporter.error("Assimp threw while importing: {}, exception: {}", request.path.string(), e.what());
        return false;
    }

    if (scene == nullptr || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE)
    {
        // TODO: Temporarily don't report error because can't really control error reasons with gltf-samples scenes.
        // context.reporter.error(
        //     "Failed to import: {}, Assimp error: {}", request.path.string(), importer->GetErrorString());
        return false;
    }

    const size_t id = hash_compute(request.virtual_path);
    timestamp_record(id, request.path, version(), context.timestamp_db);

    // Meshes

    std::vector<MeshAssetHandle> mesh_handles(scene->mNumMeshes);

    for (uint32_t i = 0; i < scene->mNumMeshes; ++i)
    {
        const aiMesh* mesh = scene->mMeshes[i];

        const std::string default_name = std::format("mesh_{}", i);
        const std::string virtual_path =
            get_subasset_virtual_path(request.virtual_path, mesh->mName.C_Str(), default_name);

        const MeshCookPayload mesh_payload{
            .importer = importer,
            .mesh = mesh,
        };

        outputs.push_back({
            .asset_type = AssetType::Mesh,
            .virtual_path = virtual_path,
            .asset_mount = request.asset_mount,
            .payload = mesh_payload,
        });

        mesh_handles[i] = MeshAssetHandle{get_mesh_asset_id(virtual_path)};
    }

    // Materials

    std::vector<MaterialAssetHandle> material_handles(scene->mNumMaterials);

    for (uint32_t i = 0; i < scene->mNumMaterials; ++i)
    {
        const aiMaterial* material = scene->mMaterials[i];

        const std::string default_name = std::format("material_{}", i);
        const std::string virtual_path =
            get_subasset_virtual_path(request.virtual_path, material->GetName().C_Str(), default_name);

        const MaterialCookPayload material_payload{
            .importer = importer,
            .material = material,
            .parent_path = request.path.parent_path(),
        };

        outputs.push_back({
            .asset_type = AssetType::Material,
            .virtual_path = virtual_path,
            .asset_mount = request.asset_mount,
            .payload = material_payload,
        });

        material_handles[i] = MaterialAssetHandle{get_material_asset_id(virtual_path)};
    }

    // Prefab

    std::vector<PrefabNode> prefab_nodes{};
    std::vector<NodeMesh> node_meshes{};
    if (scene->mRootNode != nullptr)
    {
        collect_nodes(scene->mRootNode, PrefabNode::INVALID_NODE, context, prefab_nodes, node_meshes);
    }

    std::vector<PrefabMeshInfo> prefab_mesh_info{};
    prefab_mesh_info.reserve(node_meshes.size());

    for (const NodeMesh& node_mesh : node_meshes)
    {
        MIZU_ASSERT(
            node_mesh.mesh_index < mesh_handles.size(),
            "Invalid MeshIndex {}, max is {}",
            node_mesh.mesh_index,
            mesh_handles.size());

        const aiMesh* mesh = scene->mMeshes[node_mesh.mesh_index];

        MIZU_ASSERT(
            mesh->mMaterialIndex < material_handles.size(),
            "Invalid MaterialIndex {}, max is {}",
            mesh->mMaterialIndex,
            material_handles.size());

        const PrefabMeshInfo mesh_info{
            .mesh_handle = mesh_handles[node_mesh.mesh_index],
            .material_handle = material_handles[mesh->mMaterialIndex],
            .node_index = node_mesh.node_index,
        };

        prefab_mesh_info.push_back(mesh_info);
    }

    outputs.push_back({
        .asset_type = AssetType::Prefab,
        .virtual_path = request.virtual_path,
        .asset_mount = request.asset_mount,
        .payload =
            PrefabCookPayload{
                .meshes = prefab_mesh_info,
                .nodes = prefab_nodes,
            },
    });

    return true;
}

} // namespace Mizu