#pragma once

#include <charconv>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <typeindex>

#include "base/utils/enum_utils.h"

namespace Mizu
{

struct VariableTypeReflection
{
    bool is_enum;
    bool (*parse)(std::string_view str, uint8_t* dst);
    std::span<const std::string_view> (*allowed_values)();
};

struct Variable
{
    std::string name;
    std::string_view description;
    std::type_index type;
    size_t size;
    uint8_t* ptr;
    const VariableTypeReflection& type_reflection;
    bool is_debug;
};

template <typename T>
struct variable_value_traits
{
    static constexpr bool supported = meta::ReflectedEnum<T> || std::is_same_v<T, bool> || std::is_arithmetic_v<T>;

    static bool parse(std::string_view str, T& out)
    {
        if constexpr (meta::ReflectedEnum<T>)
        {
            const std::optional<T> value = meta::enum_from_string<T>(str);
            if (!value.has_value())
                return false;

            out = *value;
            return true;
        }
        else if constexpr (std::is_same_v<T, bool>)
        {
            if (str == "true" || str == "1")
            {
                out = true;
                return true;
            }

            if (str == "false" || str == "0")
            {
                out = false;
                return true;
            }

            return false;
        }
        else if constexpr (std::is_arithmetic_v<T>)
        {
            const auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), out);
            return ec == std::errc{} && ptr == str.data() + str.size();
        }
        else
        {
            return false;
        }
    }

    static std::span<const std::string_view> allowed_values()
    {
        if constexpr (meta::ReflectedEnum<T>)
            return meta::enum_traits<T>::names;
        else
            return {};
    }
};

template <typename T>
bool parse_variable(std::string_view str, uint8_t* dst)
{
    T value{};
    if (!variable_value_traits<T>::parse(str, value))
        return false;

    memcpy(dst, &value, sizeof(T));
    return true;
}

template <typename T>
const VariableTypeReflection& variable_type_reflection()
{
    static_assert(variable_value_traits<T>::supported, "Variable type is not supported");

    static constexpr VariableTypeReflection reflection{
        .is_enum = std::is_enum_v<T>,
        .parse = &parse_variable<T>,
        .allowed_values = &variable_value_traits<T>::allowed_values,
    };

    return reflection;
}

} // namespace Mizu