#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <typeindex>

#include "core/variables/variable_traits.h"

namespace Mizu
{

struct SettingMember
{
    std::string_view name;
    std::type_index type;
    size_t size;
    size_t offset;
    const VariableTypeReflection& type_reflection;
};

#define MIZU_SETTING_STRUCT_MEMBER(_type, _name, _default_value) _type _name = _default_value;

#define MIZU_SETTING_MEMBERS_VECTOR(_type, _name, _default_value)   \
    Mizu::SettingMember{                                            \
        .name = #_name,                                             \
        .type = typeid(_type),                                      \
        .size = sizeof(_type),                                      \
        .offset = offsetof(SettingStructT, _name),                  \
        .type_reflection = Mizu::variable_type_reflection<_type>(), \
    },

#define MIZU_CREATE_SETTING(_struct_name, _members)                                    \
    struct _struct_name                                                                \
    {                                                                                  \
        using SettingStructT = _struct_name;                                           \
                                                                                       \
        static constexpr std::string_view get_name() { return #_struct_name; }         \
                                                                                       \
        static std::span<const Mizu::SettingMember> get_members()                      \
        {                                                                              \
            static const std::array members = {_members(MIZU_SETTING_MEMBERS_VECTOR)}; \
            return members;                                                            \
        }                                                                              \
                                                                                       \
        _members(MIZU_SETTING_STRUCT_MEMBER)                                           \
    }

} // namespace Mizu
