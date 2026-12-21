#include "prefab_cooker.h"

#include "base/debug/assert.h"
#include "base/debug/profiling.h"

namespace Mizu
{

bool PrefabCooker::should_cook(const CookRequest&, const TimestampDb&) const
{
    // Filtering done by importer
    return true;
}

void PrefabCooker::cook(const CookRequest& request, const CookContext& context, std::vector<SinkRequest>& outputs)
{
    MIZU_PROFILE_SCOPED;

    const PrefabCookPayload* payload = request.payload.get_if<PrefabCookPayload>();
    if (payload == nullptr)
    {
        MIZU_ASSERT(false, "Wrong payload type");
        return;
    }

    const PrefabAssetMetadata metadata{
        .num_meshes = static_cast<uint32_t>(payload->meshes.size()),
        .num_nodes = static_cast<uint32_t>(payload->nodes.size()),
    };

    const size_t total_size = prefab_serialized_metadata_size(metadata) + metadata.get_total_size_bytes();

    std::span<uint8_t> data = context.allocator.allocate(total_size);
    MIZU_ASSERT(data.size() == total_size, "Failed to allocated data for Prefab");

    const size_t data_offset = prefab_serialize_metadata(metadata, data);
    memcpy(data.data() + data_offset, payload->meshes.data(), payload->meshes.size() * sizeof(PrefabMeshInfo));
    memcpy(
        data.data() + data_offset + metadata.get_nodes_offset(),
        payload->nodes.data(),
        payload->nodes.size() * sizeof(PrefabNode));

    const std::string filename = std::to_string(get_prefab_asset_id(request.virtual_path));
    outputs.push_back({
        .filename = filename,
        .data = data,
    });
}

} // namespace Mizu