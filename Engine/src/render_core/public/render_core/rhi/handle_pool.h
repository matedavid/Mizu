#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <queue>
#include <utility>
#include <vector>

#include "base/debug/assert.h"

#include "render_core/rhi/handle.h"
#include "render_core/rhi/retire_queue.h"

namespace Mizu
{

template <typename Stored, typename T = Stored>
class HandlePool : public IHandlePool<T>
{
  public:
    using HandleT = Handle<T>;

    static constexpr uint32_t SLOTS_PER_CHUNK = 256;
    static constexpr uint32_t MAX_SLOTS = HandleT::MAX_INDEX + 1;

    HandlePool(RetireQueue& retire_queue) : m_retire_queue(retire_queue) {}
    ~HandlePool() override
    {
        for (uint32_t index = 0; index < m_num_slots; ++index)
        {
            Slot& slot = get_slot(index);
            if (slot.is_live)
                get_object(slot)->~Stored();
        }
    }

    HandlePool(const HandlePool&) = delete;
    HandlePool& operator=(const HandlePool&) = delete;

    template <typename... Args>
    HandleT create(Args&&... args)
    {
        const uint32_t index = allocate_slot();
        Slot& slot = get_slot(index);

        new (slot.memory) Stored(std::forward<Args>(args)...);
        slot.is_live = true;
        slot.is_managed = false;

        return HandleT::create(*this, index, slot.generation.load(std::memory_order_relaxed));
    }

    void destroy(HandleT handle) override
    {
        if (!invalidate(handle))
            return;

        m_retire_queue.push(RetireFunction::create([this, index = handle.get_index()]() { free_slot(index); }));
    }

    void destroy_immediate(HandleT handle) override
    {
        if (invalidate(handle))
            free_slot(handle.get_index());
    }

    Stored& get(HandleT handle) override
    {
        validate_access(handle);
        return *get_object(get_slot(handle.get_index()));
    }

    const Stored& get(HandleT handle) const override
    {
        validate_access(handle);
        return *get_object(get_slot(handle.get_index()));
    }

    bool is_alive(HandleT handle) const override { return find_slot(handle) != nullptr; }

    void set_managed(HandleT handle, bool managed) override
    {
        validate_access(handle);

        Slot& slot = get_slot(handle.get_index());
        MIZU_ASSERT(
            slot.is_managed != managed,
            "A handle must have exactly one owner (index: {}, generation: {})",
            handle.get_index(),
            handle.get_generation());

        slot.is_managed = managed;
    }

    uint32_t get_live_count() const
    {
        std::lock_guard lock{m_mutex};
        return m_num_live;
    }

    template <typename Func>
    void for_each_live(Func&& func)
    {
        for (uint32_t index = 0; index < m_num_slots; ++index)
        {
            Slot& slot = get_slot(index);
            if (!slot.is_live)
                continue;

            const Stored& object = *get_object(slot);
            func(HandleT::create(*this, index, slot.generation.load(std::memory_order_relaxed)), object);
        }
    }

  private:
    struct Slot
    {
        alignas(Stored) std::byte memory[sizeof(Stored)];

        std::atomic<uint64_t> generation = 1;
        bool is_live = false;
        bool is_managed = false;
    };

    using Chunk = std::array<Slot, SLOTS_PER_CHUNK>;

    static constexpr uint32_t MAX_CHUNKS = MAX_SLOTS / SLOTS_PER_CHUNK;
    static_assert(MAX_SLOTS % SLOTS_PER_CHUNK == 0);

    RetireQueue& m_retire_queue;

    std::array<std::unique_ptr<Chunk>, MAX_CHUNKS> m_chunks{};

    mutable std::mutex m_mutex{};
    std::queue<uint32_t> m_free_indices{};
    uint32_t m_num_slots = 0;
    uint32_t m_num_live = 0;

    uint32_t allocate_slot()
    {
        std::lock_guard lock{m_mutex};

        m_num_live += 1;

        if (!m_free_indices.empty())
        {
            const uint32_t index = m_free_indices.front();
            m_free_indices.pop();
            return index;
        }

        MIZU_VERIFY(m_num_slots < MAX_SLOTS, "HandlePool is full, it has reached the limit of {} slots", MAX_SLOTS);

        const uint32_t index = m_num_slots++;
        if (index % SLOTS_PER_CHUNK == 0)
        {
            m_chunks[index / SLOTS_PER_CHUNK] = std::make_unique<Chunk>();
        }

        return index;
    }

    bool invalidate(HandleT handle)
    {
        MIZU_ASSERT(
            is_alive(handle),
            "Trying to destroy an invalid or stale handle (index: {}, generation: {})",
            handle.get_index(),
            handle.get_generation());

        Slot* slot = find_slot(handle);
        if (slot == nullptr)
            return false;

        MIZU_ASSERT(
            !slot->is_managed,
            "Trying to destroy a handle owned by a UniqueHandle (index: {}, generation: {})",
            handle.get_index(),
            handle.get_generation());

        // Wraps to 0 on overflow, which no handle uses, so the slot is left disabled.
        const uint64_t next_generation = (handle.get_generation() + 1) & HandleT::MAX_GENERATION;

        uint64_t expected_generation = handle.get_generation();
        if (!slot->generation.compare_exchange_strong(
                expected_generation, next_generation, std::memory_order_acq_rel, std::memory_order_relaxed))
        {
            return false;
        }

        slot->is_live = false;

        std::lock_guard lock{m_mutex};
        m_num_live -= 1;

        return true;
    }

    void free_slot(uint32_t index)
    {
        Slot& slot = get_slot(index);
        get_object(slot)->~Stored();

        if (slot.generation.load(std::memory_order_relaxed) == 0)
            return;

        std::lock_guard lock{m_mutex};
        m_free_indices.push(index);
    }

    Slot& get_slot(uint32_t index) const
    {
        const std::unique_ptr<Chunk>& chunk = m_chunks[index / SLOTS_PER_CHUNK];
        return (*chunk)[index % SLOTS_PER_CHUNK];
    }

    Slot* find_slot(HandleT handle) const
    {
        if (handle.get_generation() == 0)
            return nullptr;

        const uint32_t index = handle.get_index();

        const std::unique_ptr<Chunk>& chunk = m_chunks[index / SLOTS_PER_CHUNK];
        if (chunk == nullptr)
            return nullptr;

        Slot& slot = (*chunk)[index % SLOTS_PER_CHUNK];
        return slot.generation.load(std::memory_order_acquire) == handle.get_generation() ? &slot : nullptr;
    }

    void validate_access(HandleT handle) const
    {
        MIZU_ASSERT(
            is_alive(handle),
            "Trying to use an invalid or stale handle (index: {}, generation: {})",
            handle.get_index(),
            handle.get_generation());
    }

    static Stored* get_object(Slot& slot) { return std::launder(reinterpret_cast<Stored*>(slot.memory)); }
};

template <typename Stored, typename T = Stored>
class TransientHandlePool : public IHandlePool<T>
{
  public:
    using HandleT = Handle<T>;

    TransientHandlePool(uint32_t capacity)
    {
        MIZU_ASSERT(capacity <= HandleT::MAX_INDEX + 1, "Capacity {} is higher than the maximum index", capacity);
        m_objects.reserve(capacity);
    }

    TransientHandlePool(const TransientHandlePool&) = delete;
    TransientHandlePool& operator=(const TransientHandlePool&) = delete;

    template <typename... Args>
    HandleT create(Args&&... args)
    {
        std::lock_guard lock{m_mutex};

        MIZU_VERIFY(
            m_objects.size() < m_objects.capacity(),
            "TransientHandlePool is full, it has reached the limit of {} objects",
            m_objects.capacity());

        const uint32_t index = static_cast<uint32_t>(m_objects.size());
        m_objects.emplace_back(std::forward<Args>(args)...);

        return HandleT::create(*this, index, m_generation.load(std::memory_order_relaxed));
    }

    void reset()
    {
        std::lock_guard lock{m_mutex};

        m_objects.clear();
        m_generation.fetch_add(1, std::memory_order_acq_rel);
    }

    void destroy(HandleT /*handle*/) override
    {
        MIZU_UNREACHABLE("Transient handles can't be destroyed, they are invalidated when the pool is reset");
    }

    void destroy_immediate(HandleT /*handle*/) override
    {
        MIZU_UNREACHABLE("Transient handles can't be destroyed, they are invalidated when the pool is reset");
    }

    Stored& get(HandleT handle) override
    {
        validate_access(handle);
        return m_objects.data()[handle.get_index()];
    }

    const Stored& get(HandleT handle) const override
    {
        validate_access(handle);
        return m_objects.data()[handle.get_index()];
    }

    bool is_alive(HandleT handle) const override
    {
        return handle.get_generation() == m_generation.load(std::memory_order_acquire);
    }

    void set_managed(HandleT /*handle*/, bool /*managed*/) override
    {
        MIZU_UNREACHABLE("Transient handles can't be owned by a UniqueHandle");
    }

  private:
    std::mutex m_mutex{};
    std::vector<Stored> m_objects{};
    std::atomic<uint64_t> m_generation = 1;

    void validate_access(HandleT handle) const
    {
        MIZU_ASSERT(
            is_alive(handle),
            "Trying to use an invalid or stale transient handle (index: {}, generation: {})",
            handle.get_index(),
            handle.get_generation());
    }
};

} // namespace Mizu
