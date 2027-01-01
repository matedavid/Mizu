#include "render/scene/scene_renderer.h"

#include <algorithm>
#include <format>

#include "base/containers/inplace_vector.h"
#include "base/debug/assert.h"
#include "base/debug/logging.h"
#include "base/debug/profiling.h"
#include "core/runtime.h"
#if MIZU_IMGUI_ENABLED
#include "imgui/imgui_panels.h"
#endif

#include "registries/light_registry.h"
#include "registries/render_settings_registry.h"
#include "registries/render_view_registry.h"
#include "render/render_graph/render_graph_blackboard.h"
#include "render/render_graph/render_graph_builder.h"
#include "render/runtime/renderer.h"
#include "render/scene/scene_blackboard_data.h"
#include "render/scene/scene_renderer_extensions.h"
#include "render_passes/depth_render_pass.h"
#include "render_passes/gbuffer_render_pass.h"
#include "render_passes/lighting_render_pass.h"
#include "render_passes/post_processing_render_pass.h"
#include "render_passes/shadow_render_pass.h"

namespace Mizu
{

MIZU_REGISTER_SETTING(SceneRendererSettings);

static uint32_t viewport_float_to_uint(float relative, uint32_t absolute)
{
    return static_cast<uint32_t>(std::round(relative * static_cast<float>(absolute)));
}

struct ViewportRange
{
    uint32_t offset;
    uint32_t size;
};

static ViewportRange get_viewport_range(float offset, float extent, uint32_t output_size)
{
    const uint32_t size = std::clamp(viewport_float_to_uint(extent, output_size), 1u, output_size);
    const uint32_t start = std::min(viewport_float_to_uint(offset, output_size), output_size - size);

    return {.offset = start, .size = size};
}

bool SceneRenderer::init()
{
    m_module_container.add_module<CascadedShadowModule>();

    SceneRendererSettings& scene_settings = get_setting<SceneRendererSettings>();
    if (!g_render_device->get_properties().async_compute)
    {
        if (scene_settings.async_light_culling_enabled)
            MIZU_LOG_WARNING("Async compute is not supported, disabling async light culling");

        scene_settings.async_light_culling_enabled = false;
    }

#if MIZU_IMGUI_ENABLED
    ImGuiPanels::register_panel(ImGuiPanelBuilder::window("SceneRenderer").menu("Render").closed(), []() {
        ImGui::SeparatorText("SceneRendererSettings");

        SceneRendererSettings& settings = get_setting<SceneRendererSettings>();

        ImGui::Checkbox("DepthPrepassEnabled", &settings.depth_prepass_enabled);

        const bool async_compute = g_render_device->get_properties().async_compute;

        ImGui::BeginDisabled(!async_compute);
        ImGui::Checkbox("AsyncLightCullingEnabled", &settings.async_light_culling_enabled);
        ImGui::EndDisabled();

        if (!async_compute)
            ImGui::TextDisabled("Async light culling requires async compute support");
    });
#endif

    return true;
}

JobHandle SceneRenderer::create_update_jobs(const RenderModuleUpdateContext& ctx)
{
    // We need a coordinator job because we can't guarantee the dependent job that updates the RenderViewRegistry has
    // been executed, which we need to get the information to prepare the update_view jobs.

    return g_job_system
        ->schedule([this]() {
            PendingBatch batch = g_job_system->schedule_batch();

            const std::span<const RenderViewRegistryEntry> views = render_view_registry_get_views();
            m_num_render_views = static_cast<uint32_t>(views.size());

            for (uint32_t i = 0; i < views.size(); ++i)
            {
                batch.add(
                    JobDescription::create(&SceneRenderer::update_view_job, this, i)
                        .name("SceneRenderer::update_view_job"));
            }

            // Cache the settings here to mantain frame consistency.
            m_settings = get_setting<SceneRendererSettings>();

            g_job_system->wait_for(batch.submit());
        })
        .depends_on(ctx.wait_job)
        .submit();
}

void SceneRenderer::build_render_graph(
    RenderGraphBuilder& builder,
    RenderGraphBlackboard& blackboard,
    const RenderModuleFrameData& frame_data)
{
    MIZU_PROFILE_SCOPED;

    if (m_num_render_views == 0)
    {
        MIZU_LOG_ERROR("No RenderView has been created, nothing to render");
        return;
    }

    create_lights_data(blackboard);

    // If we only have one RenderView, and this view matches the frame output dimensions with offset 0, use the
    // swapchain image directly without composition.
    const bool use_output_texture = [&]() {
        if (m_num_render_views != 1)
            return false;

        const RenderViewRegistryEntry& single = *m_render_views[0].entry;

        const ViewportRect& viewport = single.viewport;
        // clang-format off
        return viewport.extent.x == 1.0f
            && viewport.extent.y == 1.0f
            && viewport.offset.x == 0.0f
            && viewport.offset.y == 0.0f;
        // clang-format on
    }();

    FrameLinearAllocator& frame_allocator = blackboard.get<RenderSystemsData>().frame_allocator;

    inplace_vector<RenderGraphResource, RenderViewConfig::MaxNumHandles> view_outputs{};

    for (uint32_t view_id = 0; view_id < m_num_render_views; ++view_id)
    {
        const RenderViewInfo& view_info = m_render_views[view_id];
        const RenderViewRegistryEntry& entry = *view_info.entry;

        const ViewportRect& viewport = entry.viewport;

        const FrameAllocation camera_allocation = frame_allocator.allocate_constant<GpuCameraInfo>();
        camera_allocation.upload(
            GpuCameraInfo{
                .view = entry.view_matrix,
                .proj = entry.proj_matrix,
                .view_proj = entry.view_proj_matrix,
                .inverse_view = glm::inverse(entry.view_matrix),
                .inverse_proj = glm::inverse(entry.proj_matrix),
                .inverse_view_proj = glm::inverse(entry.view_proj_matrix),
                .pos = entry.camera.position,
                .znear = entry.camera.znear,
                .zfar = entry.camera.zfar,
            });

        RenderGraphBlackboard view_blackboard{blackboard};

        const ImageDescription& frame_output_desc = builder.get_image_desc(frame_data.output_texture);
        const ViewportRange range_x = get_viewport_range(viewport.offset.x, viewport.extent.x, frame_output_desc.width);
        const ViewportRange range_y =
            get_viewport_range(viewport.offset.y, viewport.extent.y, frame_output_desc.height);

        RenderViewData& view_data = view_blackboard.add<RenderViewData>({
            .data = entry,
            .render_settings = view_info.render_settings,
            .width = range_x.size,
            .height = range_y.size,
            .offsetx = range_x.offset,
            .offsety = range_y.offset,
            .layer = entry.layer,
            .view_id = view_id,
            .camera_allocation = camera_allocation,
            .view_output_texture = RenderGraphResource{},
        });

        if (use_output_texture)
        {
            view_data.view_output_texture = frame_data.output_texture;
        }
        else
        {
            ImageDescription desc{};
            desc.width = view_data.width;
            desc.height = view_data.height;
            desc.format = ImageFormat::R8G8B8A8_UNORM;
            desc.flags = ImageFlagBits::MutableFormat;
            desc.name = std::format("ViewOutput_{}", view_data.layer);

            view_data.view_output_texture = builder.create_texture(desc);
            view_outputs.push_back(view_data.view_output_texture);
        }

        draw_view(builder, view_blackboard);
    }

    if (!use_output_texture)
    {
        add_views_composition_pass(builder, frame_data.output_texture, view_outputs);
    }
}

void SceneRenderer::draw_view(RenderGraphBuilder& builder, RenderGraphBlackboard& blackboard)
{
    MIZU_PROFILE_SCOPED;

    const RenderViewData& view_data = blackboard.get<RenderViewData>();
    create_view_blackboards(builder, blackboard, view_data);

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::FrameBegin, builder, blackboard);

    if (m_settings.depth_prepass_enabled)
    {
        add_depth_prepass(builder, blackboard);

        // If depth prepass is enabled, we can start light culling before and potentially overlap with gbuffer if async
        // compute is enabled
        add_light_culling_pass(builder, blackboard);

        SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::PostDepth, builder, blackboard);
    }

    add_gbuffer_pass(builder, blackboard);

    if (!m_settings.depth_prepass_enabled)
    {
        add_light_culling_pass(builder, blackboard);

        SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::PostDepth, builder, blackboard);
    }

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::PostGbuffer, builder, blackboard);

    add_cascaded_shadow_pass(builder, blackboard);

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::PreLighting, builder, blackboard);

    add_lighting_pass(builder, blackboard);

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::PostLighting, builder, blackboard);

    add_tonemapping_pass(builder, blackboard);

    add_debug_passes(builder, blackboard);

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::FrameEnd, builder, blackboard);
}

void SceneRenderer::add_debug_passes(RenderGraphBuilder& builder, RenderGraphBlackboard& blackboard) const
{
    add_light_culling_debug_pass(builder, blackboard);
    add_cascaded_shadow_debug_pass(builder, blackboard);
    add_gbuffer_debug_pass(builder, blackboard);

    SceneRendererExtensions::execute_extensions(SceneRendererExtensionPoint::Debug, builder, blackboard);
}

void SceneRenderer::add_views_composition_pass(
    RenderGraphBuilder& builder,
    RenderGraphResource output_texture,
    std::span<const RenderGraphResource> view_outputs) const
{
    struct PassData
    {
        std::array<RenderGraphResource, RenderViewConfig::MaxNumHandles> source_textures;
        RenderGraphResource output_texture;
    };

    builder.add_pass<PassData>(
        "SceneRenderer::views_composition",
        [&](RenderGraphPassBuilder& pass, PassData& data) {
            pass.set_hint(RenderGraphPassHint::Transfer);

            data.output_texture = pass.copy_dst(output_texture);
            for (uint32_t i = 0; i < view_outputs.size(); ++i)
            {
                data.source_textures[i] = pass.copy_src(view_outputs[i]);
            }
        },
        [=, this](CommandBuffer& command, const PassData& data, const RenderGraphPassResources& resources) {
            const auto output_texture = resources.get_image(data.output_texture);

            for (uint32_t view_id = 0; view_id < m_num_render_views; ++view_id)
            {
                const auto source_texture = resources.get_image(data.source_textures[view_id]);

                const RenderViewInfo& view_info = m_render_views[view_id];
                const ViewportRect& viewport = view_info.entry->viewport;

                const ViewportRange range_x =
                    get_viewport_range(viewport.offset.x, viewport.extent.x, output_texture->get_width());
                const ViewportRange range_y =
                    get_viewport_range(viewport.offset.y, viewport.extent.y, output_texture->get_height());

                const CopyImageToImageInfo info{
                    .source_offset = glm::uvec3{0},
                    .dest_offset = glm::uvec3{range_x.offset, range_y.offset, 0u},
                    .extent = glm::uvec3{range_x.size, range_y.size, 1u},
                };

                command.copy_image_to_image(source_texture, output_texture, info);
            }
        });
}

void SceneRenderer::update_view_job(uint32_t view_id)
{
    MIZU_PROFILE_SCOPED;

    const RenderViewRegistryEntry& entry = render_view_registry_get_views()[view_id];

    RenderViewInfo& view_info = m_render_views[view_id];
    view_info.entry = &entry;
    view_info.render_settings = render_settings_registry_get().resolve_view_settings(entry);

    m_module_container.get_render_module<CascadedShadowModule>().update_view(view_id, entry, view_info.render_settings);
}

void SceneRenderer::create_view_blackboards(
    RenderGraphBuilder& builder,
    RenderGraphBlackboard& blackboard,
    const RenderViewData& view_data)
{
    const RenderSystemsData& systems_data = blackboard.get<RenderSystemsData>();

    blackboard.add<DepthData>({
        .depth = builder.create_texture2d(view_data.width, view_data.height, ImageFormat::D32_SFLOAT, "Depth"),
        .depth_prepass_enabled = m_settings.depth_prepass_enabled,
    });

    blackboard.add<GbufferData>(create_gbuffer_data(builder, view_data.width, view_data.height));

    const CascadedShadowModule& cascaded_shadows_module = m_module_container.get_render_module<CascadedShadowModule>();
    const ShadowRenderSettings& shadow_settings = view_data.render_settings.resolve<ShadowRenderSettings>();
    blackboard.add<CascadedShadowData>(create_cascaded_shadow_data(
        builder,
        systems_data.frame_allocator,
        cascaded_shadows_module.get_view_data(view_data.view_id),
        shadow_settings));

    blackboard.add<LightCullingData>(create_light_culling_data(
        builder, view_data.width, view_data.height, blackboard.get<LightsData>(), systems_data.frame_allocator));

    blackboard.add<LightingData>({
        .lighting_output = builder.create_texture2d(
            view_data.width, view_data.height, ImageFormat::R32G32B32A32_SFLOAT, "LightingOutput"),
    });
}

void SceneRenderer::create_lights_data(RenderGraphBlackboard& blackboard)
{
    FrameLinearAllocator& frame_allocator = blackboard.get<RenderSystemsData>().frame_allocator;

    const LightRegistry& light_registry = light_registry_get();

    const std::span<const GpuPointLight> point_lights = light_registry.get_point_lights();
    const std::span<const GpuDirectionalLight> directional_lights = light_registry.get_directional_lights();

    LightsData& lights_data = blackboard.add<LightsData>();
    lights_data.point_lights_allocation =
        frame_allocator.allocate_structured<GpuPointLight>(std::max<size_t>(point_lights.size(), 1));
    lights_data.directional_lights_allocation =
        frame_allocator.allocate_structured<GpuDirectionalLight>(std::max<size_t>(directional_lights.size(), 1));

    lights_data.num_point_lights = static_cast<uint32_t>(point_lights.size());
    lights_data.num_directional_lights = static_cast<uint32_t>(directional_lights.size());
    lights_data.point_lights_allocation.upload(point_lights);
    lights_data.directional_lights_allocation.upload(directional_lights);
}

} // namespace Mizu