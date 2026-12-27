#pragma once

#include <atomic>
#include <chrono>
#include <functional>

#include "mizu_render_module.h"
#include "render/runtime/render_frame_timing.h"

namespace Mizu
{

class GameRenderer;

class MIZU_RENDER_API RenderLoop
{
  public:
    RenderLoop(GameRenderer& game_renderer, std::function<void()> shutdown_job);

    void create_update_jobs();
    void request_stop();

  private:
    GameRenderer& m_game_renderer;
    std::function<void()> m_shutdown_job;
    std::atomic<bool> m_stop_requested = false;

    RenderFrameTiming m_frame_timing;
    std::chrono::high_resolution_clock::time_point m_start_time;
    std::chrono::high_resolution_clock::time_point m_last_time;

    void prepare_frame_job();
    void end_frame_job() const;
    void minimized_job() const;
    void apply_state_manager_updates() const;
    void recursive_job();
    void shutdown_job() const;

    RenderFrameTiming get_frame_timing();
};

} // namespace Mizu
