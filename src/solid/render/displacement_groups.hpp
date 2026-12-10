#pragma once
// Which meshes of a scene the tracers dice for Displacement (shader-graph.md SG-007 "Dicing"),
// and the host-side inputs of their dicing and displacement, shared by the CUDA and Embree
// tracers. A diced mesh is one (mesh, Material) pair: every instance of the mesh with that
// Material shares it, diced at the finest instance's edge factors. The first instance places
// the program's World inputs (Particle Info cannot reach Displacement, decision O4).
#include "dicing_plan.hpp"
#include "ray_camera.hpp"
#include "scene.hpp"

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace vecto::solid {

// True when the Material's program has a `displacement` segment and its scale is not 0.
[[nodiscard]] bool material_displaces(const Scene& scene, const Material& material);

// The uniform scale of a transform (cube root of its determinant's magnitude), 1 when degenerate.
[[nodiscard]] double transform_scale(const Transform& transform);

struct DisplacedGroup {
  std::uint32_t mesh{};
  std::uint32_t material{};
  std::vector<std::uint32_t> instances; // scene instances that show it, in scene order
  float scale{};                        // mesh-local units per unit of (D - midlevel)
  float midlevel{.5f};
};

[[nodiscard]] std::vector<DisplacedGroup> displaced_groups(const Scene& scene);

// The dicing camera of a film: its camera and its size in film pixels.
[[nodiscard]] DicingCamera dicing_camera(const RayCamera& camera, unsigned width, unsigned height);

// What a group's dicing depends on besides the base mesh: the camera, the rate and where its
// instances are. A dicing is current while these are equal.
struct DicingTarget {
  DicingCamera camera{};
  float rate{1};
  std::vector<Transform> transforms;
  friend bool operator==(const DicingTarget& a, const DicingTarget& b) {
    return a.camera.clip_from_world == b.camera.clip_from_world && a.camera.film_width == b.camera.film_width &&
           a.camera.film_height == b.camera.film_height && a.camera.position == b.camera.position &&
           a.camera.orthographic == b.camera.orthographic && a.rate == b.rate && a.transforms == b.transforms;
  }
};

[[nodiscard]] DicingTarget dicing_target(const Scene& scene, const DisplacedGroup& group, const DicingCamera& camera);

// A self-contained planning job: owns copies of the base mesh's positions and indices, so it can
// run on another thread while the scene changes.
struct DicingJob {
  std::vector<glm::vec3> positions;
  std::vector<std::uint32_t> indices;
  DicingTarget target;
  std::uint64_t byte_budget{~0ull};
  std::uint32_t bytes_per_micro_vertex{24};
  std::uint32_t bytes_per_micro_triangle{80};
};

[[nodiscard]] DicingJob dicing_job(const Mesh& mesh, DicingTarget target, std::uint64_t byte_budget);
[[nodiscard]] DicingPlan run_dicing_job(const DicingJob& job);
// Plans `job` on a detached thread, off the render worker. Unlike std::async's, the returned
// future never blocks in its destructor: a dicing nobody wants any more just finishes unread.
[[nodiscard]] std::future<DicingPlan> start_dicing(DicingJob job);
// Whether a started plan can be taken without waiting.
[[nodiscard]] bool dicing_ready(const std::future<DicingPlan>& plan);

// Per base triangle: the barycentric length of one micro-edge of its finest patch, the step
// the displacement kernels take for the finite-difference normal (micro_displacement.hpp).
[[nodiscard]] std::vector<float> dicing_triangle_steps(const DicingPlan& plan, std::size_t triangle_count);

// What a diced mesh's displaced positions depend on besides its dicing: the Material, its
// program words, pool rows and texture slots, the textures they read and the instance that
// places World inputs. A value edit changes these and reruns displacement without redicing.
struct DisplacementValues {
  Material material;
  std::vector<std::uint32_t> words;
  std::vector<float> pool;
  std::vector<SurfaceMap> maps;
  std::vector<const CanvasTexture*> textures;
  Transform placement;
  float scale{};
  float midlevel{};
  friend bool operator==(const DisplacementValues&, const DisplacementValues&) = default;
};

[[nodiscard]] DisplacementValues displacement_values(const Scene& scene, const DisplacedGroup& group);

// The status-line note when a dicing was coarsened to fit memory (SG-007 "Memory bound").
[[nodiscard]] std::string displacement_memory_note(float effective_rate);

} // namespace vecto::solid
