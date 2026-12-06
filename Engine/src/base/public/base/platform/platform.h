#pragma once

namespace Mizu
{

enum class Platform
{
    Windows,
    Linux,
};

constexpr Platform get_current_platform()
{
#if MIZU_PLATFORM_WINDOWS
    return Platform::Windows;
#elif MIZU_PLATFORM_UNIX
    return Platform::Linux;
#else
#error "Unsupported platform"
#endif
}

} // namespace Mizu
