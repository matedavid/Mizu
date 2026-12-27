#include "vulkan_types.h"

#include "base/debug/logging.h"

#include "vulkan_context.h"

namespace Mizu::Vulkan
{

VkBufferUsageFlags get_vulkan_buffer_usage(BufferUsageBits usage)
{
    VkBufferUsageFlags vulkan_usage = 0;

    if (usage & BufferUsageBits::VertexBuffer)
        vulkan_usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;

    if (usage & BufferUsageBits::IndexBuffer)
        vulkan_usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

    if (usage & BufferUsageBits::ConstantBuffer)
        vulkan_usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;

    if (usage & BufferUsageBits::ShaderResource)
        vulkan_usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    if (usage & BufferUsageBits::UnorderedAccess)
        vulkan_usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    if (usage & BufferUsageBits::TransferSrc)
        vulkan_usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    if (usage & BufferUsageBits::TransferDst)
        vulkan_usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    if (usage & BufferUsageBits::RtxAccelerationStructureStorage)
        vulkan_usage |=
            (VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);

    if (usage & BufferUsageBits::RtxAccelerationStructureInputReadOnly)
        vulkan_usage |=
            (VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
             | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);

    if (usage & BufferUsageBits::RtxShaderBindingTable)
        vulkan_usage |= (VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);

    if (usage & BufferUsageBits::IndirectBuffer)
        vulkan_usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;

    return vulkan_usage;
}

VkIndexType get_vulkan_index_type(IndexBufferFormat format)
{
    switch (format)
    {
    case IndexBufferFormat::UInt16:
        return VK_INDEX_TYPE_UINT16;
    case IndexBufferFormat::UInt32:
        return VK_INDEX_TYPE_UINT32;
    }
}

VkImageType get_vulkan_image_type(ImageType type)
{
    switch (type)
    {
    case ImageType::Image1D:
        return VK_IMAGE_TYPE_1D;
    case ImageType::Image2D:
        return VK_IMAGE_TYPE_2D;
    case ImageType::Image3D:
        return VK_IMAGE_TYPE_3D;
    case ImageType::Cubemap:
        // https://registry.khronos.org/vulkan/specs/1.3-extensions/html/vkspec.html#VUID-VkImageCreateInfo-flags-00949
        return VK_IMAGE_TYPE_2D;
    }
}

VkFormat get_vulkan_image_format(ImageFormat format)
{
    switch (format)
    {
    case ImageFormat::R32_SFLOAT:
        return VK_FORMAT_R32_SFLOAT;
    case ImageFormat::R16G16_SFLOAT:
        return VK_FORMAT_R16G16_SFLOAT;
    case ImageFormat::R32G32_SFLOAT:
        return VK_FORMAT_R32G32_SFLOAT;
    case ImageFormat::R32G32B32_SFLOAT:
        return VK_FORMAT_R32G32B32_SFLOAT;
    case ImageFormat::R8G8B8A8_SRGB:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case ImageFormat::R8G8B8A8_UNORM:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case ImageFormat::R16G16B16A16_SFLOAT:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case ImageFormat::R32G32B32A32_SFLOAT:
        return VK_FORMAT_R32G32B32A32_SFLOAT;
    case ImageFormat::B8G8R8A8_SRGB:
        return VK_FORMAT_B8G8R8A8_SRGB;
    case ImageFormat::B8G8R8A8_UNORM:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case ImageFormat::D32_SFLOAT:
        return VK_FORMAT_D32_SFLOAT;
    }
}

VkImageLayout get_vulkan_image_resource_state(ImageResourceState state)
{
    switch (state)
    {
    case ImageResourceState::Undefined:
        return VK_IMAGE_LAYOUT_UNDEFINED;
    case ImageResourceState::ShaderReadOnly:
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case ImageResourceState::UnorderedAccess:
        return VK_IMAGE_LAYOUT_GENERAL;
    case ImageResourceState::TransferSrc:
        return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case ImageResourceState::TransferDst:
        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case ImageResourceState::ColorAttachment:
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case ImageResourceState::DepthStencilAttachment:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case ImageResourceState::DepthStencilReadOnly:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    case ImageResourceState::Present:
        return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    }
}

VkImageUsageFlags get_vulkan_image_usage(ImageUsageBits usage, ImageFormat format)
{
    VkImageUsageFlags vulkan_usage = 0;

    const bool has_usage_attachment = usage & ImageUsageBits::Attachment;
    if (has_usage_attachment && is_depth_format(format))
        vulkan_usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    else if (has_usage_attachment)
        vulkan_usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    if (usage & ImageUsageBits::Sampled)
        vulkan_usage |= VK_IMAGE_USAGE_SAMPLED_BIT;

    if (usage & ImageUsageBits::UnorderedAccess)
        vulkan_usage |= VK_IMAGE_USAGE_STORAGE_BIT;

    if (usage & ImageUsageBits::TransferSrc)
        vulkan_usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    if (usage & ImageUsageBits::TransferDst)
        vulkan_usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    return vulkan_usage;
}

VkImageCreateFlags get_vulkan_image_flags(ImageFlagBits flags, ImageType type)
{
    VkImageCreateFlags vulkan_flags = 0;

    if (type == ImageType::Cubemap)
        vulkan_flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    if (flags & ImageFlagBits::MutableFormat)
        vulkan_flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;

    return vulkan_flags;
}

VkFilter get_vulkan_filter(ImageFilter filter)
{
    switch (filter)
    {
    case ImageFilter::Nearest:
        return VK_FILTER_NEAREST;
    case ImageFilter::Linear:
        return VK_FILTER_LINEAR;
    }
}

VkSamplerAddressMode get_vulkan_sampler_address_mode(ImageAddressMode mode)
{
    switch (mode)
    {
    case ImageAddressMode::Repeat:
        return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case ImageAddressMode::MirroredRepeat:
        return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case ImageAddressMode::ClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case ImageAddressMode::ClampToBorder:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    }
}

VkBorderColor get_vulkan_border_color(BorderColor color)
{
    switch (color)
    {
    case BorderColor::FloatTransparentBlack:
        return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    case BorderColor::IntTransparentBlack:
        return VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;
    case BorderColor::FloatOpaqueBlack:
        return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    case BorderColor::IntOpaqueBlack:
        return VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    case BorderColor::FloatOpaqueWhite:
        return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    case BorderColor::IntOpaqueWhite:
        return VK_BORDER_COLOR_INT_OPAQUE_WHITE;
    }
}

VkSharingMode get_vulkan_sharing_mode(ResourceSharingMode mode)
{
    switch (mode)
    {
    case ResourceSharingMode::Exclusive:
        return VK_SHARING_MODE_EXCLUSIVE;
    case ResourceSharingMode::Concurrent:
        return VK_SHARING_MODE_CONCURRENT;
    }
}

VkPresentModeKHR get_vulkan_present_mode(PresentMode mode)
{
    switch (mode)
    {
    case PresentMode::Fifo:
        return VK_PRESENT_MODE_FIFO_KHR;
    case PresentMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case PresentMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
}

void get_vulkan_queue_families_array(typed_bitset<CommandBufferType> bitset, QueueFamiliesArray& out_queue_families)
{
    static constexpr std::array queue_families = {
        CommandBufferType::Graphics, CommandBufferType::Compute, CommandBufferType::Transfer};

    for (CommandBufferType type : queue_families)
    {
        if (bitset.test(type) && VulkanContext.device->is_queue_available(type))
        {
            out_queue_families.push_back(VulkanContext.device->get_native_queue(type).family());
        }
        else if (bitset.test(type) && !VulkanContext.device->is_queue_available(type))
        {
            MIZU_LOG_WARNING("Trying to use a queue family that is not available, ignoring");
        }
    }
}

VkAttachmentLoadOp get_vulkan_load_operation(LoadOperation op)
{
    switch (op)
    {
    case LoadOperation::Load:
        return VK_ATTACHMENT_LOAD_OP_LOAD;
    case LoadOperation::Clear:
        return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case LoadOperation::DontCare:
        return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
}

VkAttachmentStoreOp get_vulkan_store_operation(StoreOperation op)
{
    switch (op)
    {
    case StoreOperation::Store:
        return VK_ATTACHMENT_STORE_OP_STORE;
    case StoreOperation::DontCare:
        return VK_ATTACHMENT_STORE_OP_DONT_CARE;
    case StoreOperation::None:
        return VK_ATTACHMENT_STORE_OP_NONE;
    }
}

MemoryRequirements get_vulkan_memory_requirements(
    const VkMemoryRequirements& reqs,
    const VkMemoryDedicatedRequirements& dedicated_reqs)
{
    DedicatedAllocation dedicated = DedicatedAllocation::None;
    if (dedicated_reqs.requiresDedicatedAllocation == VK_TRUE)
        dedicated = DedicatedAllocation::Required;
    else if (dedicated_reqs.prefersDedicatedAllocation == VK_TRUE)
        dedicated = DedicatedAllocation::Preferred;

    return MemoryRequirements{
        .size = reqs.size,
        .alignment = reqs.alignment,
        .memory_type_bits = reqs.memoryTypeBits,
        .dedicated = dedicated,
    };
}

} // namespace Mizu::Vulkan
