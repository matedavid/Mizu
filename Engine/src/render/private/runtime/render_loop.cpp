#include "render/runtime/render_loop.h"

#include "base/debug/assert.h"
#include "base/debug/profiling.h"
#include "core/runtime.h"

#include "render/runtime/game_renderer.h"
#include "state_manager/state_manager_coordinator.h"

namespace Mizu
{

RenderLoop::RenderLoop(GameRenderer& game_renderer, std::function<void()> shutdown_job)
    : m_game_renderer(game_renderer)
    , m_shutdown_job(std::move(shutdown_job))
{
    m_start_time = std::chrono::high_resolution_clock::now();
    m_last_time = m_start_time;
}

void RenderLoop::create_update_jobs()
{
    const bool minimized = !m_game_renderer.acquire_swapchain_image();

    const JobHandle prepare_frame_job =
        g_job_system->schedule(&RenderLoop::prepare_frame_job, this).name("RenderPrepareFrame").submit();

    JobHandle update_job;
    if (!minimized)
    {
        update_job = m_game_renderer.create_update_jobs(prepare_frame_job);
    }
    else
    {
        update_job = g_job_system->schedule(&RenderLoop::minimized_job, this)
                         .name("RenderMinimizedJob")
                         .depends_on(prepare_frame_job)
                         .submit();
    }

    const JobHandle end_frame_job =
        g_job_system->schedule(&RenderLoop::end_frame_job, this).name("RenderEndFrame").depends_on(update_job).submit();

    g_job_system->schedule(&RenderLoop::recursive_job, this)
        .name("RenderRecursiveJob")
        .depends_on(end_frame_job)
        .submit();
}

void RenderLoop::request_stop()
{
    m_stop_requested.store(true, std::memory_order_relaxed);
}

void RenderLoop::prepare_frame_job()
{
    MIZU_PROFILE_SCOPED;

    m_frame_timing = get_frame_timing();

    apply_state_manager_updates();
    m_game_renderer.prepare_frame(m_frame_timing);
}

void RenderLoop::end_frame_job() const
{
    m_game_renderer.end_frame();
}

void RenderLoop::minimized_job() const
{
    MIZU_PROFILE_SCOPED;

    constexpr uint64_t MINIMIZED_WAIT_MS = 5;

    // TODO: I think, instead of constantly polling, implement a time system in JobSystem, for example yield_for(time)
    // or a delay to the submission to only kick the job when a certain time has passed
    const auto resume_time = std::chrono::high_resolution_clock::now() + std::chrono::milliseconds(MINIMIZED_WAIT_MS);
    while (std::chrono::high_resolution_clock::now() < resume_time)
    {
        g_job_system->yield();
    }
}

void RenderLoop::apply_state_manager_updates() const
{
    g_state_manager_coordinator->rend_apply_updates({
        .render_time_us = m_frame_timing.render_time_us,
    });
}

void RenderLoop::recursive_job()
{
    if (!m_stop_requested.load(std::memory_order_relaxed))
        create_update_jobs();
    else
        shutdown_job();
}

void RenderLoop::shutdown_job() const
{
    m_shutdown_job();
}

RenderFrameTiming RenderLoop::get_frame_timing()
{
    const auto time_now = std::chrono::high_resolution_clock::now();
    const auto frame_delta = time_now - m_last_time;

    const auto elapsed_us_signed =
        std::chrono::duration_cast<std::chrono::microseconds>(time_now - m_start_time).count();
    MIZU_ASSERT(elapsed_us_signed >= 0, "Elapsed time must be greater or equal than 0");

    m_last_time = time_now;

    RenderFrameTiming frame_timing{};
    frame_timing.render_time_us = static_cast<uint64_t>(elapsed_us_signed);
    frame_timing.frame_delta_seconds = std::chrono::duration<double>(frame_delta).count();

    return frame_timing;
}

} // namespace Mizu
