#pragma once

#include <concepts>
#include <utility>

namespace Mizu
{

struct StaticInit
{
    template <std::invocable F>
    explicit StaticInit(F&& func)
    {
        std::forward<F>(func)();
    }
};

#define MIZU_STATIC_INIT(name, ...)              \
    static Mizu::StaticInit s_static_init_##name \
    {                                            \
        __VA_ARGS__                              \
    }

} // namespace Mizu