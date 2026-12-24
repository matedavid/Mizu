#pragma once

#include <cstdint>

#include "render_core/rhi/handle.h"

namespace Mizu
{

class Fence
{
  public:
    virtual ~Fence() = default;

    virtual uint64_t get_completed_value() const = 0;
    virtual void wait(uint64_t value) const = 0;
    virtual void signal(uint64_t value) = 0;
};

using FenceHandle = Handle<Fence>;

struct SyncPoint
{
    FenceHandle fence{};
    uint64_t value = 0;

    bool is_valid() const { return fence.is_valid(); }
    bool is_complete() const { return !fence.is_valid() || fence->get_completed_value() >= value; }

    void wait() const
    {
        if (fence.is_valid())
            fence->wait(value);
    }
};

} // namespace Mizu
