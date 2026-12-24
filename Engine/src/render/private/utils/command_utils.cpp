#include "render/utils/command_utils.h"

#include "render_core/rhi/queue.h"

#include "render/runtime/renderer.h"

namespace Mizu
{

void CommandUtils::submit_single_time(CommandBufferType type, const SubmitSingleTimeFunc& func)
{
    const CommandBufferHandle handle = g_render_device->create_command_buffer(type);
    CommandBuffer& command = g_render_device->get(handle);

    command.begin();

    func(command);

    command.end();

    g_render_device->get_queue(type).submit(handle).wait();
    g_render_device->destroy_immediate(handle);
}

} // namespace Mizu
