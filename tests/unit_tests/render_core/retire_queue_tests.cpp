#include <catch2/catch_all.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <vector>

#include "render_core/rhi/handle_pool.h"
#include "render_core/rhi/retire_queue.h"

using namespace Mizu;

class BackendTestFence : public Fence
{
  public:
    uint64_t get_completed_value() const override { return m_value; }
    void wait(uint64_t) const override {}
    void signal(uint64_t value) override { m_value = value; }

  private:
    uint64_t m_value = 0;
};

class TestFence
{
  public:
    void signal(uint64_t value) { m_handle->signal(value); }
    FenceHandle get() const { return m_handle; }

  private:
    RetireQueue m_pool_queue{};
    HandlePool<BackendTestFence, Fence> m_pool{m_pool_queue};
    FenceHandle m_handle = m_pool.create();
};

static RetireQueue::SyncPoints at(const TestFence& fence, uint64_t value)
{
    return RetireQueue::SyncPoints{SyncPoint{fence.get(), value}};
}

static void close_and_collect(RetireQueue& queue, const RetireQueue::SyncPoints& sync_points)
{
    queue.close_batch();
    queue.collect(sync_points);
}

static RetireFunction append(std::vector<uint32_t>& output, uint32_t value)
{
    return RetireFunction::create([&output, value]() { output.push_back(value); });
}

TEST_CASE("RetireQueue keeps functions until their sync points complete", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence fence{};
    std::vector<uint32_t> output{};

    REQUIRE(queue.empty());

    queue.push(append(output, 1));
    queue.push(append(output, 2));
    REQUIRE_FALSE(queue.empty());

    close_and_collect(queue, at(fence, 1));
    REQUIRE(output.empty());
    REQUIRE_FALSE(queue.empty());

    queue.push(append(output, 3));

    fence.signal(1);
    close_and_collect(queue, at(fence, 2));
    REQUIRE(output == std::vector<uint32_t>{1, 2});
    REQUIRE_FALSE(queue.empty());

    fence.signal(2);
    close_and_collect(queue, at(fence, 2));
    REQUIRE(output == std::vector<uint32_t>{1, 2, 3});
    REQUIRE(queue.empty());
}

TEST_CASE("RetireQueue waits for all the sync points of a batch", "[RenderCore]")
{
    RetireQueue queue{};
    std::array<TestFence, 2> fences{};
    std::vector<uint32_t> output{};

    const RetireQueue::SyncPoints sync_points{
        SyncPoint{fences[0].get(), 1}, SyncPoint{fences[1].get(), 1}, SyncPoint{}};

    queue.push(append(output, 1));

    fences[0].signal(1);
    close_and_collect(queue, sync_points);
    REQUIRE(output.empty());

    fences[1].signal(1);
    close_and_collect(queue, sync_points);
    REQUIRE(output == std::vector<uint32_t>{1});
}

TEST_CASE("RetireQueue does not run a batch before the previous ones", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence slow_fence{}, fast_fence{};
    std::vector<uint32_t> output{};

    queue.push(append(output, 1));
    close_and_collect(queue, at(slow_fence, 1));

    fast_fence.signal(1);
    queue.push(append(output, 2));
    close_and_collect(queue, at(fast_fence, 1));
    REQUIRE(output.empty());

    slow_fence.signal(1);
    close_and_collect(queue, at(fast_fence, 1));
    REQUIRE(output == std::vector<uint32_t>{1, 2});
}

TEST_CASE("RetireQueue collect only takes the functions closed by close_batch", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence fence{};
    std::vector<uint32_t> output{};

    queue.push(append(output, 1));
    queue.close_batch();

    // Simulates another thread retiring something while the sync points are being read
    queue.push(append(output, 2));

    queue.collect(at(fence, 0));
    REQUIRE(output == std::vector<uint32_t>{1});
    REQUIRE_FALSE(queue.empty());

    close_and_collect(queue, at(fence, 0));
    REQUIRE(output == std::vector<uint32_t>{1, 2});
}

TEST_CASE("RetireQueue collect without a new batch still runs completed batches", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence fence{};
    std::vector<uint32_t> output{};

    queue.push(append(output, 1));
    close_and_collect(queue, at(fence, 1));

    fence.signal(1);
    close_and_collect(queue, at(fence, 5));
    REQUIRE(output == std::vector<uint32_t>{1});
    REQUIRE(queue.empty());
}

TEST_CASE("RetireQueue functions can push new functions", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence fence{};
    std::vector<uint32_t> output{};

    queue.push(RetireFunction::create([&]() {
        output.push_back(1);
        queue.push(append(output, 2));
    }));

    SECTION("collect leaves them for the next call")
    {
        close_and_collect(queue, at(fence, 0));
        REQUIRE(output == std::vector<uint32_t>{1});
        REQUIRE_FALSE(queue.empty());

        close_and_collect(queue, at(fence, 0));
        REQUIRE(output == std::vector<uint32_t>{1, 2});
    }

    SECTION("flush runs them")
    {
        queue.flush(at(fence, 0));
        REQUIRE(output == std::vector<uint32_t>{1, 2});
    }

    REQUIRE(queue.empty());
}

TEST_CASE("RetireQueue flush runs closed and open batches in order", "[RenderCore]")
{
    RetireQueue queue{};
    TestFence fence{};
    std::vector<uint32_t> output{};

    queue.push(append(output, 1));
    close_and_collect(queue, at(fence, 1));
    queue.push(append(output, 2));
    REQUIRE(output.empty());

    fence.signal(1);
    queue.flush(at(fence, 1));

    REQUIRE(output == std::vector<uint32_t>{1, 2});
    REQUIRE(queue.empty());
}

TEST_CASE("RetireQueue supports pushing from multiple threads while collecting", "[RenderCore]")
{
    static constexpr uint32_t NUM_THREADS = 4;
    static constexpr uint32_t PUSHES_PER_THREAD = 10'000;

    RetireQueue queue{};
    TestFence fence{};

    std::array<std::vector<uint32_t>, NUM_THREADS> outputs{};
    std::atomic<uint32_t> num_finished = 0;

    std::vector<std::thread> threads{};
    for (uint32_t i = 0; i < NUM_THREADS; ++i)
    {
        threads.emplace_back([&, i]() {
            for (uint32_t value = 0; value < PUSHES_PER_THREAD; ++value)
            {
                queue.push(append(outputs[i], value));
            }

            num_finished += 1;
        });
    }

    while (num_finished != NUM_THREADS)
    {
        close_and_collect(queue, at(fence, 0));
    }

    for (std::thread& thread : threads)
    {
        thread.join();
    }

    queue.flush(at(fence, 0));
    REQUIRE(queue.empty());

    for (const std::vector<uint32_t>& output : outputs)
    {
        REQUIRE(output.size() == PUSHES_PER_THREAD);
        REQUIRE(std::ranges::is_sorted(output));
    }
}
