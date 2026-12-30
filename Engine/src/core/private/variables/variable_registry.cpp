#include "core/variables/variable_registry.h"

namespace Mizu
{

VariableRegistry& VariableRegistry::get()
{
    static VariableRegistry instance{};
    return instance;
}

bool VariableRegistry::add(const Variable& variable)
{
    std::unique_lock lock(m_mutex);

    const Variable* entry = find_variable(variable.name);
    if (entry != nullptr)
        return false;

    const auto [it, _] = m_variables_by_name.emplace(variable.name, variable);

    if (variable.is_debug)
    {
        m_debug_variables.push_back(&it->second);
    }

    return true;
}

bool VariableRegistry::set_value(std::string_view name, uint8_t* value_ptr, size_t size, std::type_index type)
{
    std::unique_lock lock(m_mutex);

    Variable* entry = find_variable(name);
    if (entry == nullptr)
    {
        MIZU_LOG_ERROR("Failed to find variable with name {}", name);
        return false;
    }

    if (entry->type != type || entry->size != size)
    {
        MIZU_LOG_ERROR(
            "Variable with name {} does not match type (type: {} != {}, size: {} != {})",
            name,
            entry->type.name(),
            type.name(),
            entry->size,
            size);
        return false;
    }

    memcpy(entry->ptr, value_ptr, size);
    return true;
}

bool VariableRegistry::set_value_string(std::string_view name, std::string_view value)
{
    std::unique_lock lock(m_mutex);

    Variable* entry = find_variable(name);
    if (entry == nullptr)
    {
        MIZU_LOG_ERROR("Failed to find variable with name {}", name);
        return false;
    }

    if (!entry->type_reflection.parse(value, entry->ptr))
    {
        const std::span<const std::string_view> allowed = entry->type_reflection.allowed_values();
        if (allowed.empty())
        {
            MIZU_LOG_ERROR(
                "Can't parse '{}' as a value of variable '{}', which is a '{}'", value, name, entry->type.name());
        }
        else
        {
            std::string allowed_str{};
            for (const std::string_view allowed_value : allowed)
            {
                if (!allowed_str.empty())
                    allowed_str += ", ";

                allowed_str += allowed_value;
            }

            MIZU_LOG_ERROR("'{}' is not a valid value of variable '{}', expected one of: {}", value, name, allowed_str);
        }

        return false;
    }

    return true;
}

Variable* VariableRegistry::find_variable(std::string_view name)
{
    if (auto it = m_variables_by_name.find(name); it != m_variables_by_name.end())
        return &it->second;

    return nullptr;
}

const Variable* VariableRegistry::find_variable(std::string_view name) const
{
    if (const auto it = m_variables_by_name.find(name); it != m_variables_by_name.end())
        return &it->second;

    return nullptr;
}

} // namespace Mizu