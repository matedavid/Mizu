#pragma once

#include <utility>

namespace Mizu
{

template <typename Func>
class Defer
{
  public:
    Defer(Func&& func) : m_func(std::move(func)) {}
    ~Defer() { m_func(); }

  private:
    Func m_func{};
};

#define MIZU_DEFER_CONCAT_IMPL(_a, _b) _a##_b
#define MIZU_DEFER_CONCAT(_a, _b) MIZU_DEFER_CONCAT_IMPL(_a, _b)
#define MIZU_DEFER(...) ::Mizu::Defer MIZU_DEFER_CONCAT(_defer_, __COUNTER__)(__VA_ARGS__)

} // namespace Mizu