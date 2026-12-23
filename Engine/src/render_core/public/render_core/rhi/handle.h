#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>

#include "base/debug/assert.h"
#include "base/utils/hash.h"

namespace Mizu
{

// Forward declarations
template <typename T>
class IHandlePool;

template <typename T>
class Handle
{
  public:
    using ValueType = uint32_t;

    static constexpr uint32_t INDEX_BITS = 20;
    static constexpr uint32_t GENERATION_BITS = 12;

    static constexpr uint32_t MAX_INDEX = (ValueType{1} << INDEX_BITS) - 1;
    static constexpr uint32_t MAX_GENERATION = (ValueType{1} << GENERATION_BITS) - 1;

    static_assert(
        INDEX_BITS + GENERATION_BITS == std::numeric_limits<ValueType>::digits,
        "INDEX_BITS + GENERATION_BITS must use all the bits of ValueType");

    Handle() = default;

    static constexpr Handle create(IHandlePool<T>& pool, uint32_t index, uint32_t generation)
    {
        Handle handle{};
        handle.m_value = (static_cast<ValueType>(generation) << INDEX_BITS) | index;
        handle.m_pool = &pool;
        return handle;
    }

    constexpr bool is_valid() const { return m_value != 0; }

    constexpr uint32_t get_index() const { return static_cast<uint32_t>(m_value & MAX_INDEX); }
    constexpr uint32_t get_generation() const { return static_cast<uint32_t>(m_value >> INDEX_BITS); }

    bool is_alive() const { return is_valid() && m_pool->is_alive(*this); }

    const T* operator->() const
    {
        MIZU_ASSERT(is_valid(), "Trying to use an invalid handle");
        return &m_pool->get(*this);
    }

    constexpr bool operator==(const Handle& other) const = default;

  private:
    ValueType m_value = 0;
    IHandlePool<T>* m_pool = nullptr;

    friend class Device;
    template <typename U>
    friend class UniqueHandle;
    friend struct std::hash<Handle>;
};

template <typename T>
class IHandlePool
{
  public:
    virtual ~IHandlePool() = default;

    virtual void destroy(Handle<T> handle) = 0;
    virtual void destroy_immediate(Handle<T> handle) = 0;
    virtual const T& get(Handle<T> handle) const = 0;
    virtual bool is_alive(Handle<T> handle) const = 0;
    virtual void set_managed(Handle<T> handle, bool managed) = 0;
};

template <typename T>
class UniqueHandle
{
  public:
    using HandleT = Handle<T>;

    UniqueHandle() = default;
    UniqueHandle(HandleT handle) : m_handle(handle)
    {
        if (m_handle.is_valid())
            m_handle.m_pool->set_managed(m_handle, true);
    }

    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) : m_handle(std::exchange(other.m_handle, {})) {}

    UniqueHandle& operator=(UniqueHandle&& other)
    {
        if (this != &other)
        {
            reset();
            m_handle = std::exchange(other.m_handle, {});
        }

        return *this;
    }

    HandleT release()
    {
        if (m_handle.is_valid())
            m_handle.m_pool->set_managed(m_handle, false);

        return std::exchange(m_handle, {});
    }

    void reset()
    {
        const HandleT handle = release();
        if (handle.is_valid())
            handle.m_pool->destroy(handle);
    }

    bool is_valid() const { return m_handle.is_valid(); }

    HandleT get() const { return m_handle; }
    operator HandleT() const { return m_handle; }

    const T* operator->() const { return m_handle.operator->(); }

  private:
    HandleT m_handle{};
};

} // namespace Mizu

template <typename T>
struct std::hash<Mizu::Handle<T>>
{
    size_t operator()(const Mizu::Handle<T>& handle) const { return Mizu::hash_compute(handle.m_value); }
};
