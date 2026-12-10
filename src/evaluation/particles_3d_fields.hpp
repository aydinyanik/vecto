#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core {
inline constexpr std::string_view kParticle3DForceFieldChannel = "physics.force.influence";
inline constexpr std::string_view kParticle3DConditionFieldChannel = "particles3d.condition_field";
inline constexpr std::string_view kParticle3DKillFieldChannel = "particles3d.kill_field";

// Empty when GPU particles read this Field (particles-3d.md 7.5); otherwise why its layers are
// disabled. A stack with such a layer keeps running without it.
[[nodiscard]] std::string_view particle_3d_field_support(const FieldIntent&) noexcept;

// Writes a noise signal in the record layout of turbulence.glsl. `seconds` advances Evolution.
void particle_3d_noise_record(const ScalarNoiseSettings&, double seconds, Particle3DForce& record);

// Fields read while shading (shader-graph.md 5.6, 6.6). True when a Material graph reads this
// Field; Random and Particle Property read 0 on a surface.
[[nodiscard]] bool shading_field_reads(const FieldIntent&) noexcept;
// Empty, or why a Sample Field in a Material graph reads 0 for this Field.
[[nodiscard]] std::string_view shading_field_warning(const FieldIntent&) noexcept;
// A normalized noise as pool floats in the record layout of shader_noise_volume.hpp, padded to
// whole rows; float 11 holds the Evolution at `seconds`.
[[nodiscard]] std::vector<float> shader_noise_record(const ScalarNoiseSettings& normalized, double seconds);
// One Field stack as a shading program, read at artboard-local World points. `noises` names the
// words that must hold the pool row of each Noise record. `document` is sampled at the frame.
struct ShadingFieldProgram final {
  std::vector<std::uint32_t> words;
  std::vector<std::pair<std::uint32_t, std::vector<float>>> noises;
};
// Programs for flat particles (shader-graph.md SG-005) read the particle Field pass's frame
// instead: World points relative to the system's stable `origin`, its physics `units` per metre,
// and Random and Particle Property sources read the particle.
struct ShadingParticleFrame final {
  SpatialPoint origin;
  double units{100};
};
[[nodiscard]] ShadingFieldProgram compile_shading_field(const Document&, std::span<const FieldAssignment>,
    double seconds, double frame, const ShadingParticleFrame* particles = nullptr);

// Compiles Field stacks for field.comp, once per evaluated frame. Static stacks compile once
// and share one program across ticks; animated ones recompile per tick and still share a
// program while their words do not change. The Document must outlive the compiler.
class Particle3DFieldCompiler final {
 public:
  Particle3DFieldCompiler(const Document&, const Uuid& system);
  // A program with no layers, which reads as full influence, for a consumer that needs the
  // per-particle dispatch even when its Fields tab is empty.
  static std::uint32_t empty_program(Particle3DCoordinateFrame& step);
  // One plus the index in the step's Field programs of `owner`'s stack for `channel`, or zero when
  // nothing in it can run, which reads as full influence like any empty stack.
  std::uint32_t compile(const Uuid& owner, std::string_view channel, SpatialPoint origin, double frame,
      Particle3DCoordinateFrame& step);

 private:
  struct Stack final {
    std::vector<const AnimationTrack*> tracks;
    bool animated{};
    bool compiled{};
    std::shared_ptr<const std::vector<std::uint32_t>> words;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<const Particle3DPath>>> paths;
  };
  Stack& prepare(const Uuid& owner, std::string_view channel);
  std::unordered_map<std::string, std::shared_ptr<const Particle3DPath>> field_paths_; // By Field.
  const Document& document_;
  const ArtboardIntent* board_{};
  double units_{100};
  std::unordered_map<std::string, Stack> stacks_;
  std::optional<Document> placed_;
};
} // namespace vecto::core
