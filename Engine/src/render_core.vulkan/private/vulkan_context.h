#pragma once

#include <memory>

#include "vulkan_core.h"
#include "vulkan_debug.h"
#include "vulkan_descriptors.h"
#include "vulkan_device.h"
#include "vulkan_layout.h"

namespace Mizu::Vulkan
{

struct VulkanContextT
{
    ~VulkanContextT();

    VulkanDevice* device;
    bool validations_enabled = false;

    uint32_t frames_in_flight = 1;
    uint32_t current_frame_in_flight_idx = 0;

    std::unique_ptr<VulkanDescriptorManager> descriptor_manager;
    std::unique_ptr<VulkanDescriptorSetLayoutCache> descriptor_set_layout_cache;
    std::unique_ptr<VulkanPipelineLayoutCache> pipeline_layout_cache;

    VulkanBindingOffsets binding_offsets;
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rtx_properties;
};

extern VulkanContextT VulkanContext;

// Function pointers
extern PFN_vkGetBufferDeviceAddressKHR vkGetBufferDeviceAddressKHR;

extern PFN_vkGetAccelerationStructureDeviceAddressKHR vkGetAccelerationStructureDeviceAddressKHR;
extern PFN_vkCreateAccelerationStructureKHR vkCreateAccelerationStructureKHR;
extern PFN_vkDestroyAccelerationStructureKHR vkDestroyAccelerationStructureKHR;
extern PFN_vkCmdBuildAccelerationStructuresKHR vkCmdBuildAccelerationStructuresKHR;
extern PFN_vkGetAccelerationStructureBuildSizesKHR vkGetAccelerationStructureBuildSizesKHR;
extern PFN_vkCreateRayTracingPipelinesKHR vkCreateRayTracingPipelinesKHR;
extern PFN_vkGetRayTracingShaderGroupHandlesKHR vkGetRayTracingShaderGroupHandlesKHR;
extern PFN_vkCmdTraceRaysKHR vkCmdTraceRaysKHR;

extern PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsEXT vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
extern PFN_vkGetCalibratedTimestampsEXT vkGetCalibratedTimestampsEXT;

void initialize_rtx(VkDevice device, VkPhysicalDevice physical_device);
void initialize_calibrated_timestamps(VkInstance instance, VkDevice device);

VkDeviceAddress get_device_address(VkBuffer buffer);
VkDeviceAddress get_device_address(VkAccelerationStructureKHR as);

} // namespace Mizu::Vulkan
