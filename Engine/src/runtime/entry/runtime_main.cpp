#include "runtime/main_loop.h"

#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>

#include "base/debug/logging.h"
#include "core/cli/cli_parser.h"
#include "core/package/game_package.h"
#include "core/package/package_locator.h"
#include "core/variables/variable_registry.h"

using namespace Mizu;

static void parse_variable_args(std::span<const cli::UnclaimedOption> options)
{
    VariableRegistry& registry = VariableRegistry::get();
    for (const cli::UnclaimedOption& option : options)
    {
        registry.set_value_string(option.name, option.value);
    }
}

int main(int argc, const char* argv[])
{
    constexpr auto cli_parser =
        cli::CliParser{}.add_option<"package", "--package", "-p", std::string_view>("The package manifest file");

    const auto result = cli_parser.parse(argc, argv);
    if (result.help_requested() || result.parse_failed())
    {
        std::cout << result.help_text();
        return result.parse_failed() ? 1 : 0;
    }

    const std::string_view package_path = result.get_or<"package">("");

    const std::optional<std::filesystem::path> manifest_path =
        locate_package_manifest(package_path, argv[0], baked_package_manifest_path());
    if (!manifest_path.has_value())
    {
        MIZU_LOG_ERROR("Failed to find manifest package");
        return 1;
    }

    const std::optional<GamePackage> game_package = GamePackage::parse(*manifest_path);
    if (!game_package.has_value())
    {
        MIZU_LOG_ERROR("Failed to parse manifest package at: {}", manifest_path->string());
        return 1;
    }

    parse_variable_args(result.get_unclaimed_options());

    MainLoop main_loop{};

    if (!main_loop.init(*game_package))
        return 1;

    main_loop.run();

    return 0;
}
