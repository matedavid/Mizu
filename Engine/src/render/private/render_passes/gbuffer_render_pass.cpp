#include "render_passes/gbuffer_render_pass.h"

#include "core/variables/debug_vars.h"
#include "render_core/rhi/render_pass.h"

#include "render.pipeline/scene_renderer_debug_shaders.h"
#include "render/render_graph/render_graph_blackboard.h"
#include "render/render_graph/render_graph_builder.h"
#include "render/scene/draw_list_system.h"
#include "render/scene/scene_blackboard_data.h"
#include "render/systems/pipeline_cache.h"
#include "render/systems/sampler_state_cache.h"
#include "render/utils/fullscreen_helpers.h"
#include "render_passes/depth_render_pass.h"
#include "resources/material_system.h"
#include "scene/draw_list_view.h"

namespace Mizu
{

MIZU_DEBUG_VAR_BOOL(s_gbuffer_debug_pass, "GBuffer.draw_gbuffers", false, "Draw gbuffers");

class GBufferRasterPass : public MaterialShaderRasterPass
{
  public:
    std::string_view name() const override { return "GBuffer"; }
};

MIZU_IMPLEMENT_DRAW_LIST_RASTER_PASS(GBufferRasterPass);

GbufferData create_gbuffer_data(RenderGraphBuilder& builder, uint32_t width, uint32_t height)
{
    GbufferData data{};
    data.gbuffer0 = builder.create_texture2d(width, height, ImageFormat::R16G16_SFLOAT, "Gbuffer0_Normals");
    data.gbuffer1 = builder.create_texture2d(width, height, ImageFormat::R32G32B32A32_SFLOAT, "Gbuffer1_Albedo");
    data.gbuffer2 = builder.create_texture2d(width, height, ImageFormat::R16G16B16A16_SFLOAT, "Gbuffer2_Material");

    return data;
}

void add_gbuffer_pass(RenderGraphBuilder& builder, const RenderGraphBlackboard& blackboard)
{
    const RenderViewData& view_data = blackboard.get<RenderViewData>();
    const RenderSystemsData& systems_data = blackboard.get<RenderSystemsData>();
    const GbufferData& gbuffer_data = blackboard.get<GbufferData>();
    const DepthData& depth_data = blackboard.get<DepthData>();
    const uint32_t frame_in_flight_idx = blackboard.get<FrameData>().frame_in_flight_idx;

    struct PassData
    {
        RenderGraphResource gbuffer0;
        RenderGraphResource gbuffer1;
        RenderGraphResource gbuffer2;
        RenderGraphResource depth;

        DrawListHandle draw_list_handle;
    };

    builder.add_pass<PassData>(
        "GbufferPass",
        [&](RenderGraphPassBuilder& pass, PassData& data) {
            pass.set_hint(RenderGraphPassHint::Raster);

            data.gbuffer0 = pass.attachment_write(gbuffer_data.gbuffer0);
            data.gbuffer1 = pass.attachment_write(gbuffer_data.gbuffer1);
            data.gbuffer2 = pass.attachment_write(gbuffer_data.gbuffer2);

            if (depth_data.depth_prepass_enabled)
                data.depth = pass.attachment_read(depth_data.depth);
            else
                data.depth = pass.attachment_write(depth_data.depth);

            data.draw_list_handle = create_draw_list({
                .raster_pass = get_GBufferRasterPass(),
                .pass_builder = pass,
                .state =
                    RasterState{
                        .depth_stencil =
                            DepthStencilState{
                                .depth_test = true,
                                .depth_write = !depth_data.depth_prepass_enabled,
                                .depth_compare_op = depth_data.depth_prepass_enabled
                                                        ? DepthStencilState::DepthCompareOp::LessEqual
                                                        : DepthStencilState::DepthCompareOp::Less,
                            },
                    },
                .targets = pass.get_framebuffer_info(),
                .view = create_draw_list_view(view_data.data),
            });
        },
        [=](CommandBuffer& command, const PassData& data, const RenderGraphPassResources& resources) {
            const FramebufferAttachment gbuffer0_attachment = resources.get_framebuffer_attachment(
                data.gbuffer0, LoadOperation::Clear, StoreOperation::Store, glm::vec4{0.0f});
            const FramebufferAttachment gbuffer1_attachment = resources.get_framebuffer_attachment(
                data.gbuffer1, LoadOperation::Clear, StoreOperation::Store, glm::vec4{0.0f});
            const FramebufferAttachment gbuffer2_attachment = resources.get_framebuffer_attachment(
                data.gbuffer2, LoadOperation::Clear, StoreOperation::Store, glm::vec4{0.0f});

            const LoadOperation depth_load_operation =
                depth_data.depth_prepass_enabled ? LoadOperation::Load : LoadOperation::Clear;
            const FramebufferAttachment depth_attachment = resources.get_framebuffer_attachment(
                data.depth, depth_load_operation, StoreOperation::Store, glm::vec4{1.0f});

            RenderPassInfo render_pass{};
            render_pass.color_attachments = {
                gbuffer0_attachment,
                gbuffer1_attachment,
                gbuffer2_attachment,
            };
            render_pass.depth_stencil_attachment = depth_attachment;

            // clang-format off
            MIZU_BEGIN_DESCRIPTOR_SET_LAYOUT(GbufferPass_Layout)
                MIZU_DESCRIPTOR_SET_LAYOUT_CONSTANT_BUFFER(0, 1, ShaderType::Vertex)         // g_camera_info
                MIZU_DESCRIPTOR_SET_LAYOUT_STRUCTURED_BUFFER_SRV(0, 1, ShaderType::Fragment) // g_material_buffer
                MIZU_DESCRIPTOR_SET_LAYOUT_SAMPLER_STATE(0, 1, ShaderType::Fragment)         // g_sampler
            MIZU_END_DESCRIPTOR_SET_LAYOUT()
            // clang-format on

            const std::array writes = {
                WriteDescriptor::ConstantBuffer(0, view_data.camera_allocation.view),
                WriteDescriptor::StructuredBufferSrv(
                    0, BufferResourceView::create(systems_data.material_system.get_material_buffer())),
                WriteDescriptor::SamplerState(0, get_sampler_state({})),
            };

            const DescriptorSetHandle descriptor_set = g_render_device->allocate_descriptor_set(
                GbufferPass_Layout::get_layout(), DescriptorSetAllocationType::Transient);
            descriptor_set->update(writes);

            DrawListRasterBindings bindings{};
            bindings.add(1, descriptor_set);
            bindings.add(2, systems_data.material_system.get_bindless_descriptor_set(frame_in_flight_idx));

            command.begin_render_pass(render_pass);
            {
                const DrawListRasterPassInfo raster_pass_info{
                    .bindings = bindings,
                    .framebuffer_info = create_framebuffer_info(render_pass),
                };

                dispatch_draw_list(command, data.draw_list_handle, raster_pass_info);
            }
            command.end_render_pass();
        });
}

void add_gbuffer_debug_pass(RenderGraphBuilder& builder, const RenderGraphBlackboard& blackboard)
{
    if (!s_gbuffer_debug_pass)
        return;

    const RenderViewData& view_data = blackboard.get<RenderViewData>();
    const GbufferData& gbuffer_data = blackboard.get<GbufferData>();

    struct PassData
    {
        RenderGraphResource gbuffer0;
        RenderGraphResource gbuffer1;
        RenderGraphResource gbuffer2;

        RenderGraphResource output;
    };

    builder.add_pass<PassData>(
        "GBufferPass::Debug",
        [&](RenderGraphPassBuilder& pass, PassData& data) {
            pass.set_hint(RenderGraphPassHint::Raster);

            data.gbuffer0 = pass.read(gbuffer_data.gbuffer0);
            data.gbuffer1 = pass.read(gbuffer_data.gbuffer1);
            data.gbuffer2 = pass.read(gbuffer_data.gbuffer2);

            data.output = pass.attachment_write(view_data.view_output_texture);
        },
        [=](CommandBuffer& command, const PassData& data, const RenderGraphPassResources& resources) {
            const FramebufferAttachment color_attachment = resources.get_framebuffer_attachment(
                data.output,
                LoadOperation::Load,
                StoreOperation::Store,
                {.override_format = ImageFormat::R8G8B8A8_SRGB},
                glm::vec4{0.0f});

            RenderPassInfo pass_info{};
            pass_info.color_attachments = {color_attachment};

            const FramebufferInfo framebuffer_info = create_framebuffer_info(pass_info);

            DepthStencilState depth_stencil{};
            depth_stencil.depth_write = false;
            depth_stencil.depth_test = false;

            // clang-format off
            MIZU_BEGIN_DESCRIPTOR_SET_LAYOUT(GBufferDebugLayout)
                MIZU_DESCRIPTOR_SET_LAYOUT_TEXTURE_SRV(0, 1, ShaderType::Fragment) // g_gbuffer0
                MIZU_DESCRIPTOR_SET_LAYOUT_TEXTURE_SRV(1, 1, ShaderType::Fragment) // g_gbuffer1
                MIZU_DESCRIPTOR_SET_LAYOUT_TEXTURE_SRV(2, 1, ShaderType::Fragment) // g_gbuffer2
            MIZU_END_DESCRIPTOR_SET_LAYOUT()
            // clang-format on

            const std::array writes = {
                WriteDescriptor::TextureSrv(0, ImageResourceView::create(resources.get_image(data.gbuffer0))),
                WriteDescriptor::TextureSrv(1, ImageResourceView::create(resources.get_image(data.gbuffer1))),
                WriteDescriptor::TextureSrv(2, ImageResourceView::create(resources.get_image(data.gbuffer2))),
            };

            const DescriptorSetHandle descriptor_set = g_render_device->allocate_descriptor_set(
                GBufferDebugLayout::get_layout(), DescriptorSetAllocationType::Transient);
            descriptor_set->update(writes);

            constexpr uint32_t NUM_GBUFFERS = 3;
            constexpr float MARGIN_WIDTH_RATIO = 0.01f;
            constexpr float MARGIN_HEIGHT_RATIO = 0.04f;

            const float width = static_cast<float>(view_data.width);
            const float height = static_cast<float>(view_data.height);

            const float margin = width * MARGIN_WIDTH_RATIO;
            const float margin_top = height * MARGIN_HEIGHT_RATIO;
            const float tile_width = (width - margin * (NUM_GBUFFERS + 1)) / NUM_GBUFFERS;
            const float tile_height = tile_width * (height / width);

            command.begin_render_pass(pass_info);
            {
                const auto pipeline = get_graphics_pipeline(
                    GBufferDebugVS{},
                    GBufferDebugFS{},
                    RasterizationState{},
                    depth_stencil,
                    ColorBlendState{},
                    framebuffer_info);
                command.bind_pipeline(pipeline);

                command.bind_descriptor_set(descriptor_set, 0);

                for (uint32_t i = 0; i < NUM_GBUFFERS; ++i)
                {
                    command.set_viewport({
                        .x = margin + static_cast<float>(i) * (tile_width + margin),
                        .y = margin_top,
                        .width = tile_width,
                        .height = tile_height,
                    });

                    struct PushConstant
                    {
                        uint32_t gbuffer_idx;
                    };
                    command.push_constant(PushConstant{.gbuffer_idx = i});

                    FullscreenHelpers::draw_fullscreen_triangle(command);
                }
            }
            command.end_render_pass();
        });
}

} // namespace Mizu