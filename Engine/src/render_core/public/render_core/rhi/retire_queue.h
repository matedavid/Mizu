#pragma once

#include <algorithm>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

#include "base/containers/inplace_function.h"
#include "base/containers/inplace_vector.h"
#include "base/debug/assert.h"

#include "mizu_render_core_module.h"
#include "render_core/rhi/synchronization.h"

namespace Mizu
{

inline constexpr size_t RETIRE_FUNCTION_MEMORY_BYTES = 48;
using RetireFunction = inplace_function<RETIRE_FUNCTION_MEMORY_BYTES>;

class MIZU_RENDER_CORE_API RetireQueue
{
  public:
    static constexpr size_t NUM_SYNC_POINTS = 4;
    using SyncPoints = inplace_vector<SyncPoint, NUM_SYNC_POINTS>;

    RetireQueue() = default;

    void push(RetireFunction&& func);

    void close_batch();
    void collect(const SyncPoints& sync_points);

    void flush(const SyncPoints& sync_points);

    bool empty();

  private:
    struct ClosedBatch
    {
        std::optional<SyncPoints> sync_points;
        std::vector<RetireFunction> functions;

        bool is_complete() const
        {
            MIZU_ASSERT(sync_points.has_value(), "ClosedBatch has no sync points");
            return std::ranges::all_of(*sync_points, [](const SyncPoint& sp) { return sp.is_complete(); });
        }
    };

    std::mutex m_mutex{};
    std::vector<RetireFunction> m_open_functions{};
    std::deque<ClosedBatch> m_closed_batches{};
};

} // namespace Mizu