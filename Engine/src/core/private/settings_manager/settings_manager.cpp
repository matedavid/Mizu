#include "core/settings_manager/settings_manager.h"

#include <format>

#include "base/debug/logging.h"

#include "core/variables/variable_registry.h"

namespace Mizu
{

SettingsManager& SettingsManager::get()
{
    static SettingsManager instance{};
    return instance;
}

SettingsManager::SettingEntry* SettingsManager::register_setting_internal(
    std::type_index type,
    std::string_view name,
    std::span<const SettingMember> members,
    SettingStorage&& data)
{
    std::unique_lock lock(m_mutex);

    if (SettingEntry* registered = find_entry(type); registered != nullptr)
    {
        return registered;
    }

    if (const auto it = m_settings_by_name.find(name); it != m_settings_by_name.end())
    {
        MIZU_ASSERT(
            false, "Setting name '{}' is already registered by a different type ('{}')", name, it->second->type.name());
        return nullptr;
    }

    auto entry = std::make_unique<SettingEntry>(SettingEntry{
        .name = name,
        .type = type,
        .members = members,
        .data = std::move(data),
    });

    VariableRegistry& registry = VariableRegistry::get();
    for (const SettingMember& member : members)
    {
        const bool added = registry.add({
            .name = std::format("{}.{}", name, member.name),
            .description = "", // TODO ?
            .type = member.type,
            .size = member.size,
            .ptr = entry->data.get() + member.offset,
            .type_reflection = member.type_reflection,
            .is_debug = false,
        });

        if (!added)
        {
            MIZU_LOG_ERROR("Failed to add setting member {} from setting {}", member.name, name);
        }
    }

    SettingEntry* entry_ptr = entry.get();

    m_settings.insert({type, std::move(entry)});
    m_settings_by_name.insert({name, entry_ptr});

    return entry_ptr;
}

std::span<const SettingMember> SettingsManager::get_members(std::string_view setting_name) const
{
    std::shared_lock lock(m_mutex);

    const SettingEntry* entry = find_entry(setting_name);
    if (entry == nullptr)
    {
        MIZU_ASSERT(false, "Setting '{}' is not registered", setting_name);
        return {};
    }

    return entry->members;
}

const SettingsManager::SettingEntry* SettingsManager::find_entry(std::type_index type) const
{
    const auto it = m_settings.find(type);
    return it != m_settings.end() ? it->second.get() : nullptr;
}

SettingsManager::SettingEntry* SettingsManager::find_entry(std::type_index type)
{
    const auto it = m_settings.find(type);
    return it != m_settings.end() ? it->second.get() : nullptr;
}

const SettingsManager::SettingEntry* SettingsManager::find_entry(std::string_view setting_name) const
{
    const auto it = m_settings_by_name.find(setting_name);
    return it != m_settings_by_name.end() ? it->second : nullptr;
}

} // namespace Mizu
