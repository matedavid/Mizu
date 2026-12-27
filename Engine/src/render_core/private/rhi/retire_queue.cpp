#include "render_core/rhi/retire_queue.h"

#include "base/debug/profiling.h"

namespace Mizu
{

void RetireQueue::push(RetireFunction&& func)
{
    const std::lock_guard lock(m_mutex);

    m_open_functions.push_back(std::move(func));
}

void RetireQueue::close_batch()
{
    MIZU_ASSERT(
        m_closed_batches.empty() || m_closed_batches.back().sync_points.has_value(),
        "close_batch() called twice without collect()");

    ClosedBatch batch{};

    {
        const std::lock_guard lock(m_mutex);
        std::swap(batch.functions, m_open_functions);
    }

    if (batch.functions.empty())
        return;

    m_closed_batches.push_back(std::move(batch));
}

void RetireQueue::collect(const SyncPoints& sync_points)
{
    MIZU_PROFILE_SCOPED;

    if (!m_closed_batches.empty() && !m_closed_batches.back().sync_points.has_value())
        m_closed_batches.back().sync_points = sync_points;

    while (!m_closed_batches.empty() && m_closed_batches.front().is_complete())
    {
        ClosedBatch batch = std::move(m_closed_batches.front());
        m_closed_batches.pop_front();

        for (RetireFunction& func : batch.functions)
        {
            func();
        }
    }
}

void RetireQueue::flush(const SyncPoints& sync_points)
{
    MIZU_PROFILE_SCOPED;

    while (!empty())
    {
        close_batch();
        collect(sync_points);

        if (!m_closed_batches.empty())
        {
            MIZU_ASSERT(false, "RetireQueue::flush() called with sync points that haven't completed");
            return;
        }
    }
}

bool RetireQueue::empty()
{
    const std::lock_guard lock(m_mutex);
    return m_open_functions.empty() && m_closed_batches.empty();
}

} // namespace Mizu