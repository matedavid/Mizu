#pragma once

#include <memory>
#include <mutex>

#include "render_core/rhi/queue.h"

#include "dx12_core.h"
#include "dx12_profiling.h"

namespace Mizu::Dx12
{

class Dx12Queue : public Queue
{
  public:
    Dx12Queue(ID3D12CommandQueue* queue, CommandBufferType type);
    ~Dx12Queue() override;

    CommandBufferType get_type() const override { return m_type; }

    using Queue::submit;
    SyncPoint submit(std::span<const CommandBufferHandle> command_buffers, const SubmitInfo& info) override;

    SyncPoint bind_sparse(const SparseBindBatch& batch, const SubmitInfo& info) override;

    void wait(const SyncPoint& point) override;

    SyncPoint get_last_submitted() const override;
    void wait_idle() override;

    void collect_profiling_data();

#if MIZU_PROFILING_ENABLED
    TracyD3D12Ctx get_tracy_context() const { return m_tracy_ctx; }
#endif

    ID3D12CommandQueue* handle() const { return m_queue; }

  private:
    ID3D12CommandQueue* m_queue = nullptr;
    CommandBufferType m_type;

    UniqueHandle<Fence> m_fence;
    uint64_t m_last_value = 0;

    mutable std::mutex m_mutex;

#if MIZU_PROFILING_ENABLED
    TracyD3D12Ctx m_tracy_ctx = nullptr;
#endif
};

} // namespace Mizu::Dx12
