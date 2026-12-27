#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/quaternion.hpp>

#include "state_manager/base_state_manager.h"

#include "mizu_render_module.h"

namespace Mizu
{

MIZU_STATE_MANAGER_CREATE_HANDLE(TransformHandle);

struct TransformStaticState
{
    TransformHandle parent{};
};

struct TransformDynamicState
{
    glm::vec3 translation{0.0};
    glm::quat rotation = glm::identity<glm::quat>();
    glm::vec3 scale{1.0f};

    bool has_changed(const TransformDynamicState& previous) const
    {
        constexpr float epsilon = glm::epsilon<float>();

        const auto vec3_equal = [&](const glm::vec3& a, const glm::vec3& b, float eps) {
            return glm::all(glm::epsilonEqual(a, b, eps));
        };

        // q and -q represent the same rotation
        const auto quat_equal = [&](const glm::quat& a, const glm::quat& b, float eps) {
            return glm::all(glm::epsilonEqual(a, b, eps)) || glm::all(glm::epsilonEqual(a, -b, eps));
        };

        const bool translation_changed = !vec3_equal(translation, previous.translation, epsilon);
        const bool rotation_changed = !quat_equal(rotation, previous.rotation, epsilon);
        const bool scale_changed = !vec3_equal(scale, previous.scale, epsilon);

        return translation_changed || rotation_changed || scale_changed;
    }

    TransformDynamicState interpolate(const TransformDynamicState& target, double alpha) const
    {
        const float falpha = static_cast<float>(alpha);

        TransformDynamicState ds{};
        ds.translation = glm::mix(translation, target.translation, falpha);
        ds.rotation = glm::slerp(rotation, target.rotation, falpha);
        ds.scale = glm::mix(scale, target.scale, falpha);

        return ds;
    }
};

struct TransformConfig : BaseStateManagerConfig
{
    static constexpr uint64_t MaxNumHandles = 1024;
    static constexpr bool Interpolate = true;

    static constexpr std::string_view Identifier = "TransformStateManager";
};

using TransformStateManager =
    BaseStateManager<TransformStaticState, TransformDynamicState, TransformHandle, TransformConfig>;
using TransformStateManagerConsumer = IStateManagerConsumer<TransformStateManager>;

MIZU_RENDER_API extern TransformStateManager* g_transform_state_manager;

} // namespace Mizu
