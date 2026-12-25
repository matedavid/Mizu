#pragma once

#include <array>

#include "render_core/rhi/buffer_resource.h"
#include "render_core/rhi/command_buffer.h"
#include "render_core/rhi/image_resource.h"
#include "render_core/rhi/render_pass.h"
#include "render_core/rhi/sampler_state.h"

#include "dx12_core.h"

namespace Mizu::Dx12
{

D3D12_RESOURCE_FLAGS get_dx12_buffer_usage(BufferUsageBits usage);
D3D12_RESOURCE_STATES get_dx12_buffer_resource_state(BufferResourceState state);
DXGI_FORMAT get_dx12_index_format(IndexBufferFormat format);

DXGI_FORMAT get_dx12_image_format(ImageFormat format);
D3D12_RESOURCE_DIMENSION get_dx12_image_type(ImageType type);
D3D12_RESOURCE_FLAGS get_dx12_usage(ImageUsageBits usage, ImageFormat format);
D3D12_RESOURCE_STATES get_dx12_image_resource_state(ImageResourceState state);
D3D12_BARRIER_LAYOUT get_dx12_image_barrier_layout(ImageResourceState state);

D3D12_FILTER get_dx12_filter(ImageFilter minification, ImageFilter magnification_filter);
D3D12_TEXTURE_ADDRESS_MODE get_dx12_sampler_address_mode(ImageAddressMode mode);
std::array<float, 4> get_dx12_border_color(BorderColor color);

D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE get_dx12_load_operation(LoadOperation operation);
D3D12_RENDER_PASS_ENDING_ACCESS_TYPE get_dx12_store_operation(StoreOperation operation);

uint32_t calc_dx12_subresource_index(
    uint32_t mip_level,
    uint32_t array_layer,
    uint32_t plane_slice,
    uint32_t num_mips,
    uint32_t num_layers);
uint32_t calc_dx12_subresource_index(const ImageSubresourceLayers& layers, uint32_t num_mips, uint32_t num_layers);

} // namespace Mizu::Dx12
