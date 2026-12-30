#include <catch2/catch_all.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "core/variables/debug_vars.h"
#include "core/variables/variable_registry.h"

using namespace Mizu;

namespace
{

enum class TestVariableMode
{
    Off,
    On,
    Auto,
};

template <typename T>
Variable make_variable(std::string name, T& value)
{
    return Variable{
        .name = std::move(name),
        .description = "",
        .type = typeid(T),
        .size = sizeof(T),
        .ptr = reinterpret_cast<uint8_t*>(&value),
        .type_reflection = variable_type_reflection<T>(),
        .is_debug = false,
    };
}

} // namespace

MIZU_DEBUG_VAR(int32_t, test_debug_var_int, "test.debug_var_int", 7, "Test int variable");
MIZU_DEBUG_VAR_BOOL(test_debug_var_bool, "test.debug_var_bool", true, "Test bool variable");
MIZU_DEBUG_VAR_FLOAT(test_debug_var_float, "test.debug_var_float", 0.5f, "Test float variable");

TEST_CASE("VariableRegistry accesses variables by name", "[variable_registry]")
{
    VariableRegistry registry{};

    int32_t count = 4;
    TestVariableMode mode = TestVariableMode::Off;
    REQUIRE(registry.add(make_variable("count", count)));
    REQUIRE(registry.add(make_variable("mode", mode)));

    REQUIRE(registry.get_value<int32_t>("count") == 4);
    REQUIRE(registry.get_value<TestVariableMode>("mode") == TestVariableMode::Off);

    REQUIRE(registry.set_value<int32_t>("count", 8));
    REQUIRE(registry.set_value("mode", TestVariableMode::Auto));
    REQUIRE(count == 8);
    REQUIRE(mode == TestVariableMode::Auto);

    count = 16;
    REQUIRE(registry.get_value<int32_t>("count") == 16);
}

TEST_CASE("VariableRegistry rejects variables with a duplicated name", "[variable_registry]")
{
    VariableRegistry registry{};

    int32_t first = 1;
    int32_t second = 2;
    REQUIRE(registry.add(make_variable("value", first)));
    REQUIRE_FALSE(registry.add(make_variable("value", second)));

    REQUIRE(registry.set_value<int32_t>("value", 10));
    REQUIRE(first == 10);
    REQUIRE(second == 2);
}

TEST_CASE("VariableRegistry rejects accesses with a different type", "[variable_registry]")
{
    VariableRegistry registry{};

    int32_t count = 4;
    REQUIRE(registry.add(make_variable("count", count)));

    REQUIRE_FALSE(registry.get_value<uint32_t>("count").has_value());
    REQUIRE_FALSE(registry.get_value<double>("count").has_value());

    REQUIRE_FALSE(registry.set_value<float>("count", 8.0f));
    REQUIRE_FALSE(registry.set_value<int64_t>("count", 8));
    REQUIRE(count == 4);
}

TEST_CASE("VariableRegistry sets variables from a string", "[variable_registry]")
{
    VariableRegistry registry{};

    int32_t signed_value = 0;
    uint32_t unsigned_value = 0;
    float float_value = 0.0f;
    bool bool_value = false;
    TestVariableMode mode = TestVariableMode::Off;
    REQUIRE(registry.add(make_variable("signed", signed_value)));
    REQUIRE(registry.add(make_variable("unsigned", unsigned_value)));
    REQUIRE(registry.add(make_variable("float", float_value)));
    REQUIRE(registry.add(make_variable("bool", bool_value)));
    REQUIRE(registry.add(make_variable("mode", mode)));

    REQUIRE(registry.set_value_string("signed", "-12"));
    REQUIRE(signed_value == -12);

    REQUIRE(registry.set_value_string("unsigned", "12"));
    REQUIRE(unsigned_value == 12);

    REQUIRE(registry.set_value_string("float", "2.5"));
    REQUIRE(float_value == Catch::Approx(2.5f));

    REQUIRE(registry.set_value_string("bool", "true"));
    REQUIRE(bool_value);
    REQUIRE(registry.set_value_string("bool", "0"));
    REQUIRE_FALSE(bool_value);
    REQUIRE(registry.set_value_string("bool", "1"));
    REQUIRE(bool_value);
    REQUIRE(registry.set_value_string("bool", "false"));
    REQUIRE_FALSE(bool_value);

    REQUIRE(registry.set_value_string("mode", "Auto"));
    REQUIRE(mode == TestVariableMode::Auto);
}

TEST_CASE("VariableRegistry rejects strings that don't match the variable type", "[variable_registry]")
{
    VariableRegistry registry{};

    int32_t signed_value = 3;
    uint32_t unsigned_value = 4;
    bool bool_value = true;
    TestVariableMode mode = TestVariableMode::On;
    REQUIRE(registry.add(make_variable("signed", signed_value)));
    REQUIRE(registry.add(make_variable("unsigned", unsigned_value)));
    REQUIRE(registry.add(make_variable("bool", bool_value)));
    REQUIRE(registry.add(make_variable("mode", mode)));

    REQUIRE_FALSE(registry.set_value_string("signed", "1024a"));
    REQUIRE_FALSE(registry.set_value_string("signed", ""));
    REQUIRE_FALSE(registry.set_value_string("signed", "99999999999"));
    REQUIRE(signed_value == 3);

    REQUIRE_FALSE(registry.set_value_string("unsigned", "-1"));
    REQUIRE(unsigned_value == 4);

    REQUIRE_FALSE(registry.set_value_string("bool", "no"));
    REQUIRE(bool_value);

    REQUIRE_FALSE(registry.set_value_string("mode", "Sometimes"));
    REQUIRE(mode == TestVariableMode::On);
}

TEST_CASE("Variable types report if they are an enum", "[variable_registry]")
{
    REQUIRE(variable_type_reflection<TestVariableMode>().is_enum);

    REQUIRE_FALSE(variable_type_reflection<int32_t>().is_enum);
    REQUIRE_FALSE(variable_type_reflection<float>().is_enum);
    REQUIRE_FALSE(variable_type_reflection<bool>().is_enum);
}

TEST_CASE("Variable types only report allowed values for enums", "[variable_registry]")
{
    const std::span<const std::string_view> allowed = variable_type_reflection<TestVariableMode>().allowed_values();
    REQUIRE(allowed.size() == 3);
    REQUIRE(allowed[0] == "Off");
    REQUIRE(allowed[1] == "On");
    REQUIRE(allowed[2] == "Auto");

    REQUIRE(variable_type_reflection<int32_t>().allowed_values().empty());
    REQUIRE(variable_type_reflection<float>().allowed_values().empty());
    REQUIRE(variable_type_reflection<bool>().allowed_values().empty());
}

TEST_CASE("VariableRegistry ignores unknown variables", "[variable_registry]")
{
    VariableRegistry registry{};

    REQUIRE_FALSE(registry.get_value<int32_t>("does_not_exist").has_value());

    REQUIRE_FALSE(registry.set_value<int32_t>("does_not_exist", 1));
    REQUIRE_FALSE(registry.set_value_string("does_not_exist", "1"));
    REQUIRE_FALSE(registry.get_value<int32_t>("does_not_exist").has_value());
}

TEST_CASE("Debug variables have their default value", "[variable_registry]")
{
    REQUIRE(test_debug_var_int == 7);
    REQUIRE(test_debug_var_bool);
    REQUIRE(test_debug_var_float == Catch::Approx(0.5f));
}

TEST_CASE("Debug variables are only registered when enabled", "[variable_registry]")
{
    VariableRegistry& registry = VariableRegistry::get();

#if MIZU_DEBUG_VARS_ENABLED
    REQUIRE(registry.get_value<int32_t>("test.debug_var_int") == 7);
    REQUIRE(registry.get_value<bool>("test.debug_var_bool") == true);
    REQUIRE(registry.get_value<float>("test.debug_var_float") == 0.5f);

    REQUIRE(registry.set_value_string("test.debug_var_int", "9"));
    REQUIRE(registry.set_value("test.debug_var_bool", false));
    REQUIRE(test_debug_var_int == 9);
    REQUIRE_FALSE(test_debug_var_bool);

    REQUIRE(registry.set_value<int32_t>("test.debug_var_int", 7));
    REQUIRE(registry.set_value("test.debug_var_bool", true));
#else
    REQUIRE_FALSE(registry.get_value<int32_t>("test.debug_var_int").has_value());
    REQUIRE_FALSE(registry.get_value<bool>("test.debug_var_bool").has_value());
    REQUIRE_FALSE(registry.get_value<float>("test.debug_var_float").has_value());
#endif
}
