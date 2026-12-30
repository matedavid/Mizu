#pragma once

#include "base/utils/static_init.h"

#include "core/variables/variable_registry.h"

namespace Mizu
{

#define MIZU_DEBUG_VARS_ENABLED MIZU_DEBUG

#if MIZU_DEBUG_VARS_ENABLED

#define MIZU_REGISTER_DEBUG_VAR(variable_type, string_name, description_str, variable) \
    MIZU_STATIC_INIT(variable, []() {                                                  \
        Mizu::VariableRegistry::get().add({                                            \
            .name = string_name,                                                       \
            .description = description_str,                                            \
            .type = typeid(variable_type),                                             \
            .size = sizeof(variable_type),                                             \
            .ptr = reinterpret_cast<uint8_t*>(&variable),                              \
            .type_reflection = Mizu::variable_type_reflection<variable_type>(),        \
            .is_debug = true,                                                          \
        });                                                                            \
    })

#define MIZU_DEBUG_VAR(type, code_name, string_name, default_value, description) \
    static type code_name = default_value;                                       \
    MIZU_REGISTER_DEBUG_VAR(type, string_name, description, code_name)

#else

#define MIZU_DEBUG_VAR(type, code_name, string_name, default_value, description) \
    static constexpr type code_name = default_value

#endif

#define MIZU_DEBUG_VAR_BOOL(code_name, string_name, default_value, description) \
    MIZU_DEBUG_VAR(bool, code_name, string_name, default_value, description)

#define MIZU_DEBUG_VAR_FLOAT(code_name, string_name, default_value, description) \
    MIZU_DEBUG_VAR(float, code_name, string_name, default_value, description)

#define MIZU_DEBUG_VAR_INT32(code_name, string_name, default_value, description) \
    MIZU_DEBUG_VAR(int32_t, code_name, string_name, default_value, description)

#define MIZU_DEBUG_VAR_UINT32(code_name, string_name, default_value, description) \
    MIZU_DEBUG_VAR(uint32_t, code_name, string_name, default_value, description)

} // namespace Mizu