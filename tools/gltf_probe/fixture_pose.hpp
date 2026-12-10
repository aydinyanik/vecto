#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <vector>

namespace vecto::gltf_probe {
// Framework-free immutable data and pure source-time evaluation for this bounded fixture.
// Not a general glTF importer: hierarchy, morphs and other tracks are explicitly out of scope here.
struct FixtureVertex {
    std::array<float, 3> position, normal;
    std::array<uint16_t, 4> joints;
    std::array<float, 4> weights;
};
using FixtureMatrix = std::array<float, 16>;
struct FixtureCamera {
    FixtureMatrix world;
    double vertical_fov{}, aspect{}, near_plane{}, far_plane{};
    bool operator==(const FixtureCamera&) const = default;
};
class FixturePose final {
public:
    explicit FixturePose(const char* path);
    std::vector<FixtureMatrix> evaluate(double source_seconds) const;
    FixtureCamera evaluate_camera(double source_seconds) const;
    void verify_samples() const;
    const std::vector<FixtureVertex>& vertices() const { return vertices_; }
    const std::vector<uint16_t>& indices() const { return indices_; }
private:
    std::vector<FixtureVertex> vertices_;
    std::vector<uint16_t> indices_;
    std::vector<std::array<float, 3>> pivots_;
    std::vector<FixtureMatrix> inverse_bind_;
    std::vector<float> times_;
    std::vector<std::array<float, 4>> rotations_;
    size_t animated_joint_{};
    FixtureCamera camera_{};
    std::vector<std::array<float,3>> camera_positions_;
};
}
