#include <catch2/catch_all.hpp>

#include <atomic>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "render_core/rhi/handle.h"
#include "render_core/rhi/handle_pool.h"
#include "render_core/rhi/retire_queue.h"

using namespace Mizu;

namespace HandleTests
{

class Resource
{
  public:
    virtual ~Resource() = default;
    virtual uint32_t get_value() const = 0;
};

class BackendResource : public Resource
{
  public:
    BackendResource(uint32_t value, uint32_t* num_destroyed = nullptr) : m_value(value), m_num_destroyed(num_destroyed)
    {
    }

    ~BackendResource() override
    {
        if (m_num_destroyed != nullptr)
            *m_num_destroyed += 1;
    }

    uint32_t get_value() const override { return m_value; }

  private:
    uint32_t m_value;
    uint32_t* m_num_destroyed;
};

using ResourcePool = HandlePool<BackendResource, Resource>;
using TransientResourcePool = TransientHandlePool<BackendResource, Resource>;
using ResourceHandle = Handle<Resource>;
using UniqueResourceHandle = UniqueHandle<Resource>;

} // namespace HandleTests

using namespace HandleTests;

static_assert(sizeof(ResourceHandle) == 16);
static_assert(sizeof(UniqueResourceHandle) == sizeof(ResourceHandle));
static_assert(std::is_trivially_copyable_v<ResourceHandle>);
static_assert(!std::is_copy_constructible_v<UniqueResourceHandle>);
static_assert(!std::is_copy_assignable_v<UniqueResourceHandle>);
static_assert(std::is_convertible_v<UniqueResourceHandle, ResourceHandle>);
static_assert(!std::is_convertible_v<ResourceHandle, Handle<BackendResource>>);
static_assert(std::is_same_v<decltype(std::declval<ResourcePool&>().get(ResourceHandle{})), BackendResource&>);
static_assert(
    std::is_same_v<decltype(std::declval<const ResourcePool&>().get(ResourceHandle{})), const BackendResource&>);

TEST_CASE("Handle packs index and generation", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    REQUIRE_FALSE(ResourceHandle{}.is_valid());

    const ResourceHandle first = ResourceHandle::create(pool, 0, 1);
    REQUIRE(first.is_valid());
    REQUIRE(first.get_index() == 0);
    REQUIRE(first.get_generation() == 1);

    const ResourceHandle last = ResourceHandle::create(pool, ResourceHandle::MAX_INDEX, ResourceHandle::MAX_GENERATION);
    REQUIRE(last.get_index() == ResourceHandle::MAX_INDEX);
    REQUIRE(last.get_generation() == ResourceHandle::MAX_GENERATION);

    REQUIRE(first != last);
    REQUIRE(first == ResourceHandle::create(pool, 0, 1));

    const std::unordered_set<ResourceHandle> handles{first, last, first};
    REQUIRE(handles.size() == 2);
}

TEST_CASE("HandlePool creates and destroys objects", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    const ResourceHandle first = pool.create(1u, &num_destroyed);
    const ResourceHandle second = pool.create(2u, &num_destroyed);

    REQUIRE(first != second);
    REQUIRE(pool.get_live_count() == 2);
    REQUIRE(pool.get(first).get_value() == 1);
    REQUIRE(second->get_value() == 2);

    pool.destroy(first);
    REQUIRE(pool.get_live_count() == 1);
    REQUIRE(second->get_value() == 2);

    retire_queue.flush({});
    REQUIRE(num_destroyed == 1);
    REQUIRE(second->get_value() == 2);
}

TEST_CASE("HandlePool destroy waits for the retire queue", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    const ResourceHandle handle = pool.create(1u, &num_destroyed);

    pool.destroy(handle);
    REQUIRE_FALSE(handle.is_alive());
    REQUIRE(pool.get_live_count() == 0);
    REQUIRE(num_destroyed == 0);
    REQUIRE(pool.create(2u).get_index() != handle.get_index());

    retire_queue.flush({});
    REQUIRE(num_destroyed == 1);
    REQUIRE(pool.create(3u).get_index() == handle.get_index());
}

TEST_CASE("HandlePool destroy_immediate does not use the retire queue", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    const ResourceHandle handle = pool.create(1u, &num_destroyed);

    pool.destroy_immediate(handle);
    REQUIRE_FALSE(handle.is_alive());
    REQUIRE(pool.get_live_count() == 0);
    REQUIRE(num_destroyed == 1);
    REQUIRE(retire_queue.empty());
    REQUIRE(pool.create(2u).get_index() == handle.get_index());
}

TEST_CASE("HandlePool detects stale handles", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    REQUIRE_FALSE(ResourceHandle{}.is_alive());
    REQUIRE_FALSE(ResourceHandle::create(pool, ResourceHandle::MAX_INDEX, 1).is_alive());

    const ResourceHandle stale = pool.create(1u);
    REQUIRE(stale.is_alive());

    pool.destroy_immediate(stale);
    REQUIRE_FALSE(stale.is_alive());
    REQUIRE(stale.is_valid());

    const ResourceHandle reused = pool.create(2u);
    REQUIRE(reused.get_index() == stale.get_index());
    REQUIRE(reused != stale);
    REQUIRE(reused.is_alive());
    REQUIRE_FALSE(stale.is_alive());
}

TEST_CASE("HandlePool reuses slots in the order they were freed", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    std::vector<ResourceHandle> handles{};
    for (uint32_t i = 0; i < 4; ++i)
        handles.push_back(pool.create(i));

    const std::vector<uint32_t> free_order{2, 0, 3};
    for (const uint32_t i : free_order)
        pool.destroy(handles[i]);
    retire_queue.flush({});

    for (const uint32_t i : free_order)
        REQUIRE(pool.create(i).get_index() == handles[i].get_index());

    REQUIRE(pool.create(4u).get_index() == 4);
}

TEST_CASE("HandlePool keeps reusing a slot with new generations", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    constexpr uint32_t NUM_REUSES = 10'000;

    const ResourceHandle first = pool.create(0u);
    pool.destroy_immediate(first);

    for (uint32_t generation = 2; generation <= NUM_REUSES; ++generation)
    {
        const ResourceHandle handle = pool.create(generation);
        REQUIRE(handle == ResourceHandle::create(pool, 0, generation));
        REQUIRE_FALSE(pool.is_alive(first));
        pool.destroy_immediate(handle);
    }

    REQUIRE_FALSE(pool.is_alive(ResourceHandle{}));
}

TEST_CASE("HandlePool objects keep their address when the pool grows", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    const ResourceHandle first = pool.create(0u);
    const BackendResource* address = &pool.get(first);

    std::vector<ResourceHandle> handles{};
    for (uint32_t i = 0; i < ResourcePool::SLOTS_PER_CHUNK * 3; ++i)
        handles.push_back(pool.create(i));

    REQUIRE(&pool.get(first) == address);
    for (uint32_t i = 0; i < handles.size(); ++i)
        REQUIRE(pool.get(handles[i]).get_value() == i);
}

TEST_CASE("HandlePool iterates live objects", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    const ResourceHandle first = pool.create(1u);
    const ResourceHandle second = pool.create(2u);
    const ResourceHandle third = pool.create(3u);
    pool.destroy(second);

    std::vector<ResourceHandle> handles{};
    std::vector<uint32_t> values{};
    pool.for_each_live([&](ResourceHandle handle, const BackendResource& resource) {
        handles.push_back(handle);
        values.push_back(resource.get_value());
    });

    REQUIRE(handles == std::vector<ResourceHandle>{first, third});
    REQUIRE(values == std::vector<uint32_t>{1, 3});
}

TEST_CASE("HandlePool destroys the remaining objects", "[RenderCore]")
{
    uint32_t num_destroyed = 0;

    {
        RetireQueue retire_queue{};
        ResourcePool pool{retire_queue};
        const ResourceHandle destroyed = pool.create(1u, &num_destroyed);
        pool.create(2u, &num_destroyed);

        pool.destroy_immediate(destroyed);
        REQUIRE(num_destroyed == 1);
    }

    REQUIRE(num_destroyed == 2);
}

TEST_CASE("HandlePool objects can use the pool in their constructor and destructor", "[RenderCore]")
{
    struct Node;
    using NodePool = HandlePool<Node, Node>;

    struct Node
    {
        Node(NodePool& pool_, uint32_t depth) : pool(pool_)
        {
            if (depth > 0)
                child = pool.create(pool, depth - 1);
        }

        ~Node()
        {
            if (child.is_valid())
                pool.destroy(child);
        }

        NodePool& pool;
        NodePool::HandleT child{};
    };

    RetireQueue retire_queue{};
    NodePool pool{retire_queue};

    const NodePool::HandleT root = pool.create(pool, 3u);
    REQUIRE(pool.get_live_count() == 4);

    pool.destroy(root);
    REQUIRE(pool.get_live_count() == 3);

    retire_queue.flush({});
    REQUIRE(pool.get_live_count() == 0);
}

TEST_CASE("HandlePool can be used from multiple threads", "[RenderCore]")
{
    constexpr uint32_t NUM_THREADS = 4;
    constexpr uint32_t NUM_ITERATIONS = 2000;
    constexpr uint32_t NUM_HELD = 200;

    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    std::atomic<uint32_t> num_errors = 0;
    std::atomic<uint32_t> num_finished = 0;
    std::atomic<uint64_t> shared_handle = 0;

    std::vector<std::thread> threads{};
    for (uint32_t thread_idx = 0; thread_idx < NUM_THREADS; ++thread_idx)
    {
        threads.emplace_back([&, thread_idx]() {
            std::vector<std::pair<ResourceHandle, uint32_t>> held{};

            for (uint32_t i = 0; i < NUM_ITERATIONS; ++i)
            {
                const uint32_t value = thread_idx * NUM_ITERATIONS + i;
                held.emplace_back(pool.create(value), value);

                const ResourceHandle created = held.back().first;
                const uint64_t shared = shared_handle.exchange(
                    (static_cast<uint64_t>(created.get_generation()) << 32) | created.get_index());
                pool.is_alive(
                    ResourceHandle::create(pool, static_cast<uint32_t>(shared), static_cast<uint32_t>(shared >> 32)));

                if (held.size() < NUM_HELD)
                    continue;

                for (const auto& [handle, expected] : held)
                {
                    if (!pool.is_alive(handle) || pool.get(handle).get_value() != expected)
                        num_errors += 1;

                    if (expected % 2 == 0)
                        pool.destroy(handle);
                    else
                        pool.destroy_immediate(handle);

                    if (pool.is_alive(handle))
                        num_errors += 1;
                }
                held.clear();
            }

            num_finished += 1;
        });
    }

    while (num_finished < NUM_THREADS)
    {
        retire_queue.close_batch();
        retire_queue.collect({});
    }

    for (std::thread& thread : threads)
        thread.join();
    retire_queue.flush({});

    REQUIRE(num_errors == 0);
    REQUIRE(pool.get_live_count() == 0);
}

TEST_CASE("TransientHandlePool creates objects", "[RenderCore]")
{
    TransientResourcePool pool{4};

    const ResourceHandle first = pool.create(1u);
    const ResourceHandle second = pool.create(2u);

    REQUIRE(first.is_valid());
    REQUIRE(first != second);
    REQUIRE(first.is_alive());
    REQUIRE(second.is_alive());

    REQUIRE(pool.get(first).get_value() == 1);
    REQUIRE(second->get_value() == 2);
}

TEST_CASE("TransientHandlePool reset destroys all the objects", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    TransientResourcePool pool{4};

    const ResourceHandle first = pool.create(1u, &num_destroyed);
    const ResourceHandle second = pool.create(2u, &num_destroyed);
    REQUIRE(num_destroyed == 0);

    pool.reset();
    REQUIRE(num_destroyed == 2);
    REQUIRE_FALSE(first.is_alive());
    REQUIRE_FALSE(second.is_alive());

    const ResourceHandle reused = pool.create(3u, &num_destroyed);
    REQUIRE(reused.get_index() == first.get_index());
    REQUIRE(reused != first);
    REQUIRE(reused.is_alive());
    REQUIRE(reused->get_value() == 3);
    REQUIRE_FALSE(first.is_alive());
}

TEST_CASE("TransientHandlePool can be filled again after a reset", "[RenderCore]")
{
    static constexpr uint32_t CAPACITY = 4;
    TransientResourcePool pool{CAPACITY};

    for (uint32_t frame = 0; frame < 10; ++frame)
    {
        pool.reset();

        std::vector<ResourceHandle> handles;
        for (uint32_t i = 0; i < CAPACITY; ++i)
            handles.push_back(pool.create(frame + i));

        for (uint32_t i = 0; i < CAPACITY; ++i)
            REQUIRE(handles[i]->get_value() == frame + i);
    }
}

TEST_CASE("TransientHandlePool reset does not affect other pools", "[RenderCore]")
{
    TransientResourcePool first_pool{4};
    TransientResourcePool second_pool{4};

    const ResourceHandle first = first_pool.create(1u);
    const ResourceHandle second = second_pool.create(2u);
    REQUIRE(first != second);

    first_pool.reset();
    REQUIRE_FALSE(first.is_alive());
    REQUIRE(second.is_alive());
    REQUIRE(second->get_value() == 2);
}

TEST_CASE("TransientHandlePool objects keep their address until the reset", "[RenderCore]")
{
    static constexpr uint32_t CAPACITY = 1024;
    TransientResourcePool pool{CAPACITY};

    const ResourceHandle handle = pool.create(1u);
    const Resource* address = &pool.get(handle);

    for (uint32_t i = 1; i < CAPACITY; ++i)
        pool.create(i);

    REQUIRE(&pool.get(handle) == address);
    REQUIRE(handle->get_value() == 1);
}

TEST_CASE("TransientHandlePool can be used from multiple threads", "[RenderCore]")
{
    static constexpr uint32_t NUM_THREADS = 8;
    static constexpr uint32_t NUM_HANDLES = 500;
    static constexpr uint32_t NUM_FRAMES = 10;

    TransientResourcePool pool{NUM_THREADS * NUM_HANDLES};
    std::atomic<uint32_t> num_errors = 0;

    for (uint32_t frame = 0; frame < NUM_FRAMES; ++frame)
    {
        pool.reset();

        std::vector<std::thread> threads;
        for (uint32_t thread_idx = 0; thread_idx < NUM_THREADS; ++thread_idx)
        {
            threads.emplace_back([&, thread_idx]() {
                std::vector<ResourceHandle> handles;
                for (uint32_t i = 0; i < NUM_HANDLES; ++i)
                {
                    handles.push_back(pool.create(thread_idx * NUM_HANDLES + i));
                    if (handles[i / 2]->get_value() != thread_idx * NUM_HANDLES + i / 2)
                        num_errors += 1;
                }
            });
        }

        for (std::thread& thread : threads)
            thread.join();
    }

    REQUIRE(num_errors == 0);
}

TEST_CASE("UniqueHandle destroys the object it owns", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    SECTION("When it goes out of scope")
    {
        ResourceHandle handle{};
        {
            const UniqueResourceHandle unique{pool.create(1u, &num_destroyed)};
            handle = unique;

            REQUIRE(unique.is_valid());
            REQUIRE(unique.get() == handle);
            REQUIRE(unique->get_value() == 1);
            REQUIRE(num_destroyed == 0);
        }

        REQUIRE_FALSE(handle.is_alive());

        retire_queue.flush({});
        REQUIRE(num_destroyed == 1);
    }

    SECTION("When it is reset")
    {
        UniqueResourceHandle unique{pool.create(1u, &num_destroyed)};

        unique.reset();
        retire_queue.flush({});
        REQUIRE(num_destroyed == 1);
        REQUIRE_FALSE(unique.is_valid());

        unique.reset();
        retire_queue.flush({});
        REQUIRE(num_destroyed == 1);
    }

    SECTION("When it is empty it does nothing")
    {
        {
            const UniqueResourceHandle empty{};
            const UniqueResourceHandle invalid{ResourceHandle{}};
            REQUIRE_FALSE(empty.is_valid());
            REQUIRE_FALSE(invalid.is_valid());
        }

        REQUIRE(pool.get_live_count() == 0);
    }
}

TEST_CASE("UniqueHandle moves ownership", "[RenderCore]")
{
    uint32_t num_destroyed = 0;
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    UniqueResourceHandle first{pool.create(1u, &num_destroyed)};
    const ResourceHandle first_handle = first;

    UniqueResourceHandle moved{std::move(first)};
    REQUIRE_FALSE(first.is_valid());
    REQUIRE(moved.get() == first_handle);
    REQUIRE(num_destroyed == 0);

    UniqueResourceHandle second{pool.create(2u, &num_destroyed)};
    const ResourceHandle second_handle = second;

    moved = std::move(second);
    retire_queue.flush({});
    REQUIRE(num_destroyed == 1);
    REQUIRE_FALSE(first_handle.is_alive());
    REQUIRE_FALSE(second.is_valid());
    REQUIRE(moved.get() == second_handle);

    UniqueResourceHandle& self = moved;
    moved = std::move(self);
    retire_queue.flush({});
    REQUIRE(num_destroyed == 1);
    REQUIRE(moved.get() == second_handle);
}

TEST_CASE("UniqueHandle release gives up ownership", "[RenderCore]")
{
    RetireQueue retire_queue{};
    ResourcePool pool{retire_queue};

    UniqueResourceHandle unique{pool.create(1u)};

    const ResourceHandle handle = unique.release();
    REQUIRE_FALSE(unique.is_valid());
    REQUIRE(handle.is_alive());

    pool.destroy(handle);
    REQUIRE_FALSE(handle.is_alive());
}
