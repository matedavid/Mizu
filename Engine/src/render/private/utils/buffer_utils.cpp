#include "render/utils/buffer_utils.h"

#include "render_core/rhi/command_buffer.h"
#include "render_core/rhi/image_resource.h"

#include "render/utils/command_utils.h"

namespace Mizu
{

void BufferUtils::initialize_buffer(BufferHandle resource, const uint8_t* data, size_t size)
{
    const BufferDescription staging_buffer_desc = create_staging_buffer_desc(size);
    const BufferHandle staging_buffer = g_render_device->create_buffer(staging_buffer_desc, HeapDomain::Upload);
    staging_buffer->set_data(data);

    CommandUtils::submit_single_time(CommandBufferType::Graphics, [&](CommandBuffer& command) {
        command.transition_resource(staging_buffer, BufferResourceState::Undefined, BufferResourceState::TransferSrc);
        command.transition_resource(resource, BufferResourceState::Undefined, BufferResourceState::TransferDst);

        command.copy_buffer_to_buffer(staging_buffer, resource);

        command.transition_resource(resource, BufferResourceState::TransferDst, BufferResourceState::ShaderReadOnly);
    });

    g_render_device->destroy_immediate(staging_buffer);
}

void BufferUtils::initialize_image(const ImageResource& resource, const uint8_t* data)
{
    const ImageMemoryRequirements image_memory_reqs = resource.get_image_memory_requirements();

    const BufferDescription staging_buffer_desc = create_staging_buffer_desc(image_memory_reqs.size);
    const BufferHandle staging_buffer = g_render_device->create_buffer(staging_buffer_desc, HeapDomain::Upload);

    const size_t format_size = get_image_format_size(resource.get_format());
    const size_t row_size = resource.get_width() * format_size;

    for (uint32_t height = 0; height < resource.get_height(); ++height)
    {
        const uint8_t* src_data = data + height * row_size;

        const uint64_t offset = image_memory_reqs.offset + static_cast<uint64_t>(height) * image_memory_reqs.row_pitch;
        staging_buffer->set_data(src_data, row_size, offset);
    }

    CommandUtils::submit_single_time(CommandBufferType::Graphics, [&](CommandBuffer& command) {
        command.transition_resource(staging_buffer, BufferResourceState::Undefined, BufferResourceState::TransferSrc);
        command.transition_resource(resource, ImageResourceState::Undefined, ImageResourceState::TransferDst);

        command.copy_buffer_to_image(staging_buffer, resource);

        command.transition_resource(resource, ImageResourceState::TransferDst, ImageResourceState::ShaderReadOnly);
    });

    g_render_device->destroy_immediate(staging_buffer);
}

BufferHandle BufferUtils::create_and_initialize_buffer(const BufferDescription& desc, std::span<const uint8_t> data)
{
    const BufferHandle buffer = g_render_device->create_buffer(desc);
    initialize_buffer(buffer, data.data(), data.size());

    return buffer;
}

} // namespace Mizu