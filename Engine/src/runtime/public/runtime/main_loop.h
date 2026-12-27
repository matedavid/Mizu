#pragma once

#include <memory>
#include <string_view>

namespace Mizu
{

// Forward declarations
class AssetRegistry;
class GameMain;
class GameSimulation;
class IAssetLoader;
class RenderLoop;
class SimulationLoop;
class Window;
struct GameDescription;
struct GamePackage;

extern GameMain* create_game_main();

class MainLoop
{
  public:
    MainLoop() = default;
    ~MainLoop();

    bool init(const GamePackage& package);
    void run();

  private:
    GameMain* m_game_main;
    GameSimulation* m_game_simulation;

    std::shared_ptr<Window> m_window;
    std::shared_ptr<AssetRegistry> m_asset_registry;
    std::shared_ptr<IAssetLoader> m_asset_loader;

    bool init_renderer(const GameDescription& desc, std::string_view application_name);
    bool init_simulation();

    void run_multi_threaded(SimulationLoop& simulation_loop, RenderLoop& render_loop);
};

} // namespace Mizu