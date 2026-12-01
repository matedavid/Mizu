#pragma once

namespace Mizu
{

template <typename... Args>
constexpr int discard_args(const Args&...)
{
    return 0;
}

#define MIZU_DISCARD_ARGS(...) (void)sizeof(Mizu::discard_args(__VA_ARGS__))

} // namespace Mizu
