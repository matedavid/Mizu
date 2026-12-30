#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

#include "base/debug/logging.h"

#include "core/variables/variable_traits.h"
#include "mizu_core_module.h"

namespace Mizu
{

class MIZU_CORE_API VariableRegistry
{
  public:
    static VariableRegistry& get();

    bool add(const Variable& variable);

    template <typename T>
    bool set_value(std::string_view name, T value)
    {
        return set_value(name, reinterpret_cast<uint8_t*>(&value), sizeof(T), typeid(T));
    }

    bool set_value(std::string_view name, uint8_t* value_ptr, size_t size, std::type_index type);
    bool set_value_string(std::string_view name, std::string_view value);

    template <typename T>
    std::optional<T> get_value(std::string_view name) const
    {
        std::shared_lock lock(m_mutex);

        const Variable* entry = find_variable(name);
        if (entry == nullptr)
        {
            MIZU_LOG_ERROR("Failed to find variable with name {}", name);
            return std::nullopt;
        }

        if (entry->type != typeid(T) || entry->size != sizeof(T))
        {
            MIZU_LOG_ERROR(
                "Variable with name {} does not match type (type: {} != {}, size: {} != {})",
                name,
                entry->type.name(),
                typeid(T).name(),
                entry->size,
                sizeof(T));
            return std::nullopt;
        }

        T value{};
        memcpy(&value, entry->ptr, sizeof(T));

        return value;
    }

    std::span<Variable*> get_debug_variables() { return m_debug_variables; }

  private:
    struct string_hash
    {
        using is_transparent = void;

        std::size_t operator()(std::string_view sv) const { return std::hash<std::string_view>{}(sv); }
    };

    std::unordered_map<std::string, Variable, string_hash, std::equal_to<>> m_variables_by_name{};
    std::vector<Variable*> m_debug_variables{};

    mutable std::shared_mutex m_mutex;

    Variable* find_variable(std::string_view name);
    const Variable* find_variable(std::string_view name) const;
};

} // namespace Mizu