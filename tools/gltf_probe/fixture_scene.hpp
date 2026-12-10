#pragma once
#include <memory>
namespace filament { class Engine; class Scene; class Camera; }
namespace vecto::gltf_probe {
class FixtureScene final {
public:
    FixtureScene(filament::Engine& engine, filament::Scene& scene);
    ~FixtureScene();
    void seek(double seconds);
    void seek_camera(double seconds, filament::Camera& camera, double viewport_aspect);
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
