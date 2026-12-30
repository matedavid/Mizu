#include "imgui/imgui_debug_vars.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <imgui.h>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <vector>

#include "base/debug/assert.h"
#include "core/variables/variable_registry.h"

#include "imgui/imgui_panels.h"

namespace Mizu
{

namespace
{

struct ImGuiDebugVar
{
    std::string group;
    std::string name;
    Variable* variable;
};

std::map<std::string, std::vector<ImGuiDebugVar>> s_variable_groups{};
ImGuiTextFilter s_filter{};

void draw_enum(const ImGuiDebugVar& var, std::span<const std::string_view> names)
{
    const Variable& variable = *var.variable;

    std::array<uint8_t, sizeof(uint64_t)> value{};
    MIZU_ASSERT(variable.size <= value.size(), "Enum variable {} is too big", variable.name);

    const auto is_current = [&](std::string_view name) {
        return variable.type_reflection.parse(name, value.data())
               && memcmp(value.data(), variable.ptr, variable.size) == 0;
    };

    const auto current = std::find_if(names.begin(), names.end(), is_current);
    const std::string preview = current != names.end() ? std::string(*current) : "Unknown";

    if (!ImGui::BeginCombo(var.name.c_str(), preview.c_str()))
        return;

    for (auto it = names.begin(); it != names.end(); ++it)
    {
        const std::string name{*it};
        if (ImGui::Selectable(name.c_str(), it == current))
            variable.type_reflection.parse(name, variable.ptr);
    }

    ImGui::EndCombo();
}

using DrawVariableFunc = void (*)(const ImGuiDebugVar&);

void draw_bool(const ImGuiDebugVar& var)
{
    ImGui::Checkbox(var.name.c_str(), reinterpret_cast<bool*>(var.variable->ptr));
}

template <typename T, ImGuiDataType DataType>
void draw_scalar(const ImGuiDebugVar& var)
{
    if constexpr (std::is_floating_point_v<T>)
    {
        ImGui::DragScalar(var.name.c_str(), DataType, var.variable->ptr, 0.01f, nullptr, nullptr, "%.5f");
    }
    else
    {
        const T step = 1;
        ImGui::InputScalar(var.name.c_str(), DataType, var.variable->ptr, &step);
    }
}

const std::map<std::type_index, DrawVariableFunc> s_draw_funcs{
    {typeid(bool), &draw_bool},
    {typeid(float), &draw_scalar<float, ImGuiDataType_Float>},
    {typeid(double), &draw_scalar<double, ImGuiDataType_Double>},
    {typeid(int8_t), &draw_scalar<int8_t, ImGuiDataType_S8>},
    {typeid(uint8_t), &draw_scalar<uint8_t, ImGuiDataType_U8>},
    {typeid(int16_t), &draw_scalar<int16_t, ImGuiDataType_S16>},
    {typeid(uint16_t), &draw_scalar<uint16_t, ImGuiDataType_U16>},
    {typeid(int32_t), &draw_scalar<int32_t, ImGuiDataType_S32>},
    {typeid(uint32_t), &draw_scalar<uint32_t, ImGuiDataType_U32>},
    {typeid(int64_t), &draw_scalar<int64_t, ImGuiDataType_S64>},
    {typeid(uint64_t), &draw_scalar<uint64_t, ImGuiDataType_U64>},
};

void draw_variable(const ImGuiDebugVar& var)
{
    const Variable& variable = *var.variable;

    ImGui::BeginGroup();

    if (variable.type_reflection.is_enum)
    {
        draw_enum(var, variable.type_reflection.allowed_values());
    }
    else if (const auto it = s_draw_funcs.find(variable.type); it != s_draw_funcs.end())
    {
        it->second(var);
    }
    else
    {
        ImGui::TextDisabled("%s (unsupported type)", var.name.c_str());
    }

    ImGui::EndGroup();

    if (!variable.description.empty())
        ImGui::SetItemTooltip("%s", variable.description.data());
}

void draw_all_variables()
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputTextWithHint("##Search", "Search", s_filter.InputBuf, IM_ARRAYSIZE(s_filter.InputBuf)))
        s_filter.Build();

    if (ImGui::BeginChild("##Variables"))
    {
        bool any_drawn = false;

        for (const auto& [panel_name, variables] : s_variable_groups)
        {
            ImGui::PushID(panel_name.c_str());

            bool separator_drawn = false;
            for (const ImGuiDebugVar& var : variables)
            {
                if (!s_filter.PassFilter(var.variable->name.c_str()))
                    continue;

                if (!separator_drawn)
                {
                    ImGui::SeparatorText(var.group.c_str());
                    separator_drawn = true;
                }

                draw_variable(var);
                any_drawn = true;
            }

            ImGui::PopID();
        }

        if (!any_drawn)
            ImGui::TextDisabled("No variables found");
    }
    ImGui::EndChild();
}

constexpr const char* DEBUG_VARS_MENU_NAME = "Debug Vars";
constexpr const char* DEBUG_VARS_PANEL_SUFFIX = "##DebugVars";
constexpr const char* ALL_VARS_PANEL_NAME = "All##DebugVars";

} // namespace

namespace ImGuiDebugVars
{

void register_panels()
{
    VariableRegistry& registry = VariableRegistry::get();
    for (Variable* var : registry.get_debug_variables())
    {
        MIZU_ASSERT(var != nullptr, "Debug variable shouldn't be nullptr");

        const auto pos = var->name.find('.');
        const std::string group = pos != std::string::npos ? var->name.substr(0, pos) : "NO_GROUP";
        const std::string name = pos != std::string::npos ? var->name.substr(pos + 1) : var->name;

        const std::string panel_name = group + DEBUG_VARS_PANEL_SUFFIX;

        auto it = s_variable_groups.find(panel_name);
        if (it == s_variable_groups.end())
        {
            it = s_variable_groups.emplace(panel_name, std::vector<ImGuiDebugVar>{}).first;
        }

        it->second.push_back({
            .group = group,
            .name = name,
            .variable = var,
        });
    }

    for (auto& [panel_name, variables] : s_variable_groups)
    {
        std::sort(variables.begin(), variables.end(), [](const ImGuiDebugVar& a, const ImGuiDebugVar& b) {
            return a.name < b.name;
        });

        ImGuiPanels::register_panel(ImGuiPanelBuilder::window(panel_name).menu(DEBUG_VARS_MENU_NAME).closed(), [&]() {
            for (const ImGuiDebugVar& var : variables)
            {
                draw_variable(var);
            }
        });
    }

    if (!s_variable_groups.empty())
    {
        ImGuiPanels::register_panel(
            ImGuiPanelBuilder::window(ALL_VARS_PANEL_NAME).menu(DEBUG_VARS_MENU_NAME).closed(),
            []() { draw_all_variables(); });
    }
}

} // namespace ImGuiDebugVars
} // namespace Mizu