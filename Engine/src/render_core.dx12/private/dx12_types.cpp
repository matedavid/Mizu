#include "dx12_types.h"

namespace Mizu::Dx12
{

D3D12_RESOURCE_FLAGS get_dx12_buffer_usage(BufferUsageBits usage)
{
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;

    if (usage & BufferUsageBits::UnorderedAccess)
        flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if ((usage & BufferUsageBits::RtxAccelerationStructureStorage) && !(usage & BufferUsageBits::UnorderedAccess))
        flags |= D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    return flags;
}

D3D12_RESOURCE_STATES get_dx12_buffer_resource_state(BufferResourceState state)
{
    switch (state)
    {
    case BufferResourceState::Undefined:
        return D3D12_RESOURCE_STATE_COMMON;
    case BufferResourceState::ShaderReadOnly:
        return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
               | D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    case BufferResourceState::UnorderedAccess:
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case BufferResourceState::TransferSrc:
        return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case BufferResourceState::TransferDst:
        return D3D12_RESOURCE_STATE_COPY_DEST;
    case BufferResourceState::AccelStructScratch:
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case BufferResourceState::AccelStructBuildInput:
        return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case BufferResourceState::IndirectArgument:
        return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    }
}

DXGI_FORMAT get_dx12_index_format(IndexBufferFormat format)
{
    switch (format)
    {
    case IndexBufferFormat::UInt16:
        return DXGI_FORMAT_R16_UINT;
    case IndexBufferFormat::UInt32:
        return DXGI_FORMAT_R32_UINT;
    }
}

DXGI_FORMAT get_dx12_image_format(ImageFormat format)
{
    switch (format)
    {
    case ImageFormat::R32_SFLOAT:
        return DXGI_FORMAT_R32_FLOAT;
    case ImageFormat::R16G16_SFLOAT:
        return DXGI_FORMAT_R16G16_FLOAT;
    case ImageFormat::R32G32_SFLOAT:
        return DXGI_FORMAT_R32G32_FLOAT;
    case ImageFormat::R32G32B32_SFLOAT:
        return DXGI_FORMAT_R32G32B32_FLOAT;
    case ImageFormat::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case ImageFormat::R8G8B8A8_UNORM:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case ImageFormat::R16G16B16A16_SFLOAT:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case ImageFormat::R32G32B32A32_SFLOAT:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case ImageFormat::B8G8R8A8_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case ImageFormat::B8G8R8A8_UNORM:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case ImageFormat::D32_SFLOAT:
        return DXGI_FORMAT_D32_FLOAT;
    }
}

D3D12_RESOURCE_DIMENSION get_dx12_image_type(ImageType type)
{
    switch (type)
    {
    case ImageType::Image1D:
        return D3D12_RESOURCE_DIMENSION_TEXTURE1D;
    case ImageType::Image2D:
        return D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    case ImageType::Image3D:
        return D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    case ImageType::Cubemap:
        MIZU_UNREACHABLE("Not implemented");
        return D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    }

    MIZU_UNREACHABLE("Invalid ImageType");
}

D3D12_RESOURCE_FLAGS get_dx12_usage(ImageUsageBits usage, ImageFormat format)
{
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;

    if (usage & ImageUsageBits::Attachment && is_depth_format(format))
        flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    else if (usage & ImageUsageBits::Attachment)
        flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    if (usage & ImageUsageBits::UnorderedAccess)
        flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    return flags;
}

D3D12_RESOURCE_STATES get_dx12_image_resource_state(ImageResourceState state)
{
    switch (state)
    {
    case ImageResourceState::Undefined:
        return D3D12_RESOURCE_STATE_COMMON;
    case ImageResourceState::ShaderReadOnly:
        return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case ImageResourceState::UnorderedAccess:
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case ImageResourceState::TransferSrc:
        return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case ImageResourceState::TransferDst:
        return D3D12_RESOURCE_STATE_COPY_DEST;
    case ImageResourceState::ColorAttachment:
        return D3D12_RESOURCE_STATE_RENDER_TARGET;
    case ImageResourceState::DepthStencilAttachment:
        return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    case ImageResourceState::DepthStencilReadOnly:
        return D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
               | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case ImageResourceState::Present:
        return D3D12_RESOURCE_STATE_PRESENT;
    }
}

D3D12_BARRIER_LAYOUT get_dx12_image_barrier_layout(ImageResourceState state)
{
    switch (state)
    {
    case ImageResourceState::Undefined:
        return D3D12_BARRIER_LAYOUT_UNDEFINED;
    case ImageResourceState::ShaderReadOnly:
        return D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
    case ImageResourceState::UnorderedAccess:
        return D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS;
    case ImageResourceState::TransferSrc:
        return D3D12_BARRIER_LAYOUT_COPY_SOURCE;
    case ImageResourceState::TransferDst:
        return D3D12_BARRIER_LAYOUT_COPY_DEST;
    case ImageResourceState::ColorAttachment:
        return D3D12_BARRIER_LAYOUT_RENDER_TARGET;
    case ImageResourceState::DepthStencilAttachment:
        return D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE;
    case ImageResourceState::DepthStencilReadOnly:
        return D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ_COMPUTE_QUEUE_ACCESSIBLE;
    case ImageResourceState::Present:
        return D3D12_BARRIER_LAYOUT_PRESENT;
    }
}

D3D12_FILTER get_dx12_filter(ImageFilter minification, ImageFilter magnification_filter)
{
    if (minification == ImageFilter::Nearest && magnification_filter == ImageFilter::Nearest)
    {
        return D3D12_FILTER_MIN_MAG_MIP_POINT;
    }
    else if (minification == ImageFilter::Linear && magnification_filter == ImageFilter::Linear)
    {
        return D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    }
    else if (minification == ImageFilter::Linear && magnification_filter == ImageFilter::Nearest)
    {
        return D3D12_FILTER_MIN_LINEAR_MAG_MIP_POINT;
    }
    else // minification == ImageFilter::Nearest && magnification_filter == ImageFilter::Linear
    {
        return D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
    }
}

D3D12_TEXTURE_ADDRESS_MODE get_dx12_sampler_address_mode(ImageAddressMode mode)
{
    switch (mode)
    {
    case ImageAddressMode::Repeat:
        return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case ImageAddressMode::MirroredRepeat:
        return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case ImageAddressMode::ClampToEdge:
        return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    case ImageAddressMode::ClampToBorder:
        return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    }
}

std::array<float, 4> get_dx12_border_color(BorderColor color)
{
    switch (color)
    {
    case BorderColor::FloatTransparentBlack:
    case BorderColor::IntTransparentBlack:
        return {0.0f, 0.0f, 0.0f, 0.0f};
    case BorderColor::FloatOpaqueBlack:
    case BorderColor::IntOpaqueBlack:
        return {0.0f, 0.0f, 0.0f, 1.0f};
    case BorderColor::FloatOpaqueWhite:
    case BorderColor::IntOpaqueWhite:
        return {1.0f, 1.0f, 1.0f, 1.0f};
    }
}

D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE get_dx12_load_operation(LoadOperation operation)
{
    switch (operation)
    {
    case LoadOperation::Load:
        return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;
    case LoadOperation::Clear:
        return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
    case LoadOperation::DontCare:
        return D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_DISCARD;
    }
}

D3D12_RENDER_PASS_ENDING_ACCESS_TYPE get_dx12_store_operation(StoreOperation operation)
{
    switch (operation)
    {
    case StoreOperation::Store:
        return D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
    case StoreOperation::DontCare:
    case StoreOperation::None:
        return D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_DISCARD;
    }
}

uint32_t calc_dx12_subresource_index(
    uint32_t mip_level,
    uint32_t array_layer,
    uint32_t plane_slice,
    uint32_t num_mips,
    uint32_t num_layers)
{
    // See D3D12CalcSubresource, implementing  directly because including <d3dx12/d3dx12.h> does not compile

    MIZU_ASSERT(num_mips > 0, "Image must have at least one mip level");
    MIZU_ASSERT(num_layers > 0, "Image must have at least one array layer");

    return mip_level + (array_layer * num_mips) + (plane_slice * num_mips * num_layers);
}

uint32_t calc_dx12_subresource_index(const ImageSubresourceLayers& layers, uint32_t num_mips, uint32_t num_layers)
{
    constexpr uint32_t plane_slice = 0;

    return calc_dx12_subresource_index(layers.mip_level, layers.base_array_layer, plane_slice, num_mips, num_layers);
}

} // namespace Mizu::Dx12
