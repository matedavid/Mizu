#pragma once

#include <glm/glm.hpp>

#include "base/containers/inplace_vector.h"
#include "base/utils/enum_utils.h"
#include "base/utils/hash.h"

#include "render_core/definitions/shader_types.h"
#include "render_core/rhi/descriptors.h"
#include "render_core/rhi/handle.h"
#include "render_core/rhi/render_pass.h"
#include "render_core/rhi/shader.h"

namespace Mizu
{

struct RasterizationState
{
    enum class PolygonMode
    {
        Fill,
        Line,
        Point,
    };

    enum class CullMode
    {
        None,
        Front,
        Back,
        FrontAndBack,
    };

    enum class FrontFace
    {
        CounterClockwise,
        ClockWise,
    };

    struct DepthBias
    {
        bool enabled = false;
        float constant_factor = 1.0f;
        float clamp = 0.0f;
        float slope_factor = 1.0f;

        bool operator==(const DepthBias&) const = default;
        size_t hash() const { return hash_compute(enabled, constant_factor, clamp, slope_factor); }
    };

    bool depth_clamp = false;
    // Controls whether primitives are discarded immediately before the rasterization stage.
    bool rasterizer_discard = false;
    PolygonMode polygon_mode = PolygonMode::Fill;
    CullMode cull_mode = CullMode::Back;
    FrontFace front_face = FrontFace::CounterClockwise;
    DepthBias depth_bias{};

    bool operator==(const RasterizationState&) const = default;
    size_t hash() const
    {
        return hash_compute(depth_clamp, rasterizer_discard, polygon_mode, cull_mode, front_face, depth_bias.hash());
    }
};

struct DepthStencilState
{
    enum class DepthCompareOp
    {
        Never,
        Less,
        Equal,
        LessEqual,
        Greater,
        NotEqual,
        GreaterEqual,
        Always,
    };

    bool depth_test = true;
    bool depth_write = true;
    DepthCompareOp depth_compare_op = DepthCompareOp::Less;

    bool depth_bounds_test = false;
    float min_depth_bounds = 0.0f;
    float max_depth_bounds = 1.0f;

    bool stencil_test = false;
    // TODO: Stencil stuff

    bool operator==(const DepthStencilState&) const = default;
    size_t hash() const
    {
        return hash_compute(
            depth_test,
            depth_write,
            depth_compare_op,
            depth_bounds_test,
            min_depth_bounds,
            max_depth_bounds,
            stencil_test);
    }
};

struct ColorBlendState
{
    enum class Method
    {
        None,
        PerAttachment,
        LogicOperations,
    };

    enum class BlendFactor
    {
        // TODO: There are blend factors missing, will include them as they're needed
        Zero,
        One,
        SourceAlpha,
        OneMinusSourceAlpha
    };

    using ColorComponentBitsType = uint8_t;

    // clang-format off
    enum class ColorComponentBits : ColorComponentBitsType
    {
        None  = 0,
        Red   = 1 << 0,
        Green = 1 << 1,
        Blue  = 1 << 2,
        Alpha = 1 << 3,

        All   = Red | Green | Blue | Alpha
    };
    // clang-format on

    enum class BlendOperation
    {
        Add,
        Subtract,
        ReverseSubtract,
        Min,
        Max
    };

    enum class LogicOperation
    {
        // TODO: There are logic operations missing, will include them as they're needed
        Clear,
    };

    struct AttachmentState
    {
        bool blend_enabled = false;

        BlendFactor src_color_blend_factor = BlendFactor::SourceAlpha;
        BlendFactor dst_color_blend_factor = BlendFactor::OneMinusSourceAlpha;
        BlendOperation color_blend_op = BlendOperation::Add;

        BlendFactor src_alpha_blend_factor = BlendFactor::One;
        BlendFactor dst_alpha_blend_factor = BlendFactor::Zero;
        BlendOperation alpha_blend_op = BlendOperation::Add;

        ColorComponentBits color_write_mask = ColorComponentBits::All;

        bool operator==(const AttachmentState&) const = default;
        size_t hash() const
        {
            return hash_compute(
                blend_enabled,
                src_color_blend_factor,
                dst_color_blend_factor,
                color_blend_op,
                src_alpha_blend_factor,
                dst_alpha_blend_factor,
                alpha_blend_op,
                color_write_mask);
        }
    };

    Method method = Method::None;
    LogicOperation logic_op = LogicOperation::Clear;
    inplace_vector<AttachmentState, MAX_FRAMEBUFFER_COLOR_ATTACHMENTS + 1> attachments{};
    glm::vec4 blend_constants = glm::vec4{0.0f};

    bool operator==(const ColorBlendState&) const = default;
    size_t hash() const
    {
        size_t h = hash_compute(method, logic_op, attachments.size());

        for (const AttachmentState& attachment : attachments)
        {
            hash_combine(h, attachment.hash());
        }

        hash_combine(h, blend_constants.r, blend_constants.g, blend_constants.b, blend_constants.a);

        return h;
    }
};

IMPLEMENT_ENUM_FLAGS_FUNCTIONS(ColorBlendState::ColorComponentBits, ColorBlendState::ColorComponentBitsType);
MIZU_META_ENUM_FLAGS(ColorBlendState::ColorComponentBits);

//
// GraphicsPipelineDescription
//

struct GraphicsPipelineDescription
{
    ShaderHandle vertex_shader{};
    ShaderHandle fragment_shader{};

    RasterizationState rasterization{};
    DepthStencilState depth_stencil{};
    ColorBlendState color_blend{};

    std::span<ShaderInputOutput> vertex_inputs{};

    PipelineLayoutHandle layout{};

    FramebufferInfo framebuffer_info{};
};

//
// ComputePipelineDescription
//

struct ComputePipelineDescription
{
    ShaderHandle compute_shader{};

    PipelineLayoutHandle layout{};
};

//
// RayTracingPipeline
//

struct RayTracingHitGroupDescription
{
    ShaderHandle closest_hit_shader{};
    ShaderHandle any_hit_shader{};
    ShaderHandle intersection_shader{};
};

struct RayTracingPipelineDescription
{
    static constexpr size_t MAX_VARIABLE_NUM_SHADERS = 5;

    ShaderHandle raygen_shader{};
    inplace_vector<ShaderHandle, MAX_VARIABLE_NUM_SHADERS> miss_shaders{};
    inplace_vector<RayTracingHitGroupDescription, MAX_VARIABLE_NUM_SHADERS> hit_groups{};

    PipelineLayoutHandle layout{};

    uint32_t max_ray_recursion_depth = 1;
};

//
// Pipeline
//

enum class PipelineType
{
    Graphics,
    Compute,
    RayTracing,
};

class Pipeline
{
  public:
    virtual ~Pipeline() = default;

    virtual PipelineType get_pipeline_type() const = 0;
};

using PipelineHandle = Handle<Pipeline>;

} // namespace Mizu
