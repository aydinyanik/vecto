#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "particles_3d_form_targets.hpp"
#include "particles_3d_shape_source.hpp"
#include "particles_3d_surface.hpp"
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
namespace vecto::core {
class Particle3DFieldCompiler;
// Authored 3D particle settings sampled at `frame`, and the enabled state through the
// ancestry (particles_3d_frame.cpp).
[[nodiscard]] Particle3DIntent particle_3d_sample(const Document&,const GroupIntent&,double frame);
[[nodiscard]] bool particle_3d_enabled_at(const Document&,const GroupIntent&,double frame);
// The Collide, Speed, Kill, Spin, Align, Follow Path, Repel, Flock and Change Group operators and Conditions of one system (particles-3d.md 7.4), in hierarchy
// order. An operator inside a Particle Group affects the particles of emitters in that
// group's subtree; elsewhere in the system it affects every particle. Order and
// animation tracks resolve once per evaluated frame; sample() runs per integration step.
// The Document must outlive the sampler.
// One GPU population: the births of one emitter that belong to one group (4.3). Population
// 0 is the unused system default; populations 1..E are the emitters' own (their nearest
// group), and Change Group operators add the pairs they move particles into.
struct Particle3DPopulation final {
  std::uint32_t emitter{std::numeric_limits<std::uint32_t>::max()};
  Uuid group;
  friend bool operator==(const Particle3DPopulation&,const Particle3DPopulation&) = default;
};
// `populations` extended by every (emitter, target group) pair the system's Change Group
// operators reach, transitively; structural, so animated enabled states do not change it.
[[nodiscard]] std::vector<Particle3DPopulation> particle_3d_populations(const Document&,const Uuid& system,
    std::vector<Particle3DPopulation> populations);
// An Emitter's Shape Particles Source (4.2): 1 for each population of `source` (a Particle
// Group, with the groups nested in it), of the whole system when `source` is nil or the
// system, or the own population of another emitter (`emitters` in index order), except the
// populations `emitter` births itself.
[[nodiscard]] std::vector<std::uint32_t> particle_3d_event_sources(const Document&,
    const std::vector<Particle3DPopulation>& populations,const Uuid& system,const Uuid& source,std::uint32_t emitter,
    std::span<const Uuid> emitters);
class Particle3DOperatorSampler final {
 public:
  // An operator inside a Particle Group affects the populations of that group and the groups
  // nested in it. A Condition gates the operators nested in it (4.3).
  // `fps` is the frame rate of the system's timeline (glTF models are posed in seconds).
  Particle3DOperatorSampler(const Document&,const Uuid& system,const std::vector<Particle3DPopulation>& populations,double fps);
  [[nodiscard]] bool empty() const noexcept {return sources_.empty();}
  // The system has Spin or Align operators or a Form with Align to Normal, so particles carry an
  // orientation.
  [[nodiscard]] bool turns() const noexcept {return turns_;}
  // The system has Grid Flow operators, so particles carry their segment state.
  [[nodiscard]] bool grid_flows() const noexcept {return grid_flows_;}
  // The system has Avoid operators, so particles carry their detection state.
  [[nodiscard]] bool avoids() const noexcept {return avoids_;}
  // The system has Form operators, so particles carry their Form state.
  [[nodiscard]] bool forms() const noexcept {return forms_!=0;}
  // The operators of the step [start, end) in frames into `step`, poses relative to `origin`.
  // New Follow Path tables and Avoid distance grids may use at most `path_bytes`; unchanged
  // ones are shared.
  // Field Conditions compile through `fields` when given.
  void sample(SpatialPoint origin,double start,double end,Particle3DCoordinateFrame& step,std::size_t path_bytes,
      Particle3DFieldCompiler* fields=nullptr);
  // After sample(): one plus the index in that step's conditions of the Condition `id`, or zero
  // when it is not a Condition of this system or is disabled in that step.
  [[nodiscard]] std::uint32_t condition(const Uuid& id) const noexcept;
  // Bytes `step` adds to the retained inputs: records, and path tables and distance grids not
  // in `previous`.
  [[nodiscard]] static std::size_t bytes(const Particle3DCoordinateFrame& step,const Particle3DCoordinateFrame* previous);
 private:
  struct Source final {
    const GroupIntent* group{};
    std::vector<float> populations;
    std::vector<const AnimationTrack*> placement_tracks;
    std::optional<SpatialMatrix> still; // Unanimated placement.
    std::uint32_t seed{}; // Hash of the operator's identity.
    // Follow Path: the nodes its nested paths read, whether they change over time, and
    // the last table, kept while the geometry is unchanged.
    std::vector<Uuid> path_owners;
    bool path_animated{},path_evaluated{};
    std::shared_ptr<const Particle3DPath> path;
    // Form: the table of its nested shapes (read like the Follow Path's nested paths, with paint
    // colours), the kind it was read for (particle_3d_form_shape_kind), and its place among the
    // system's Forms.
    std::shared_ptr<const Particle3DShapeSource> shape;
    std::optional<int> shape_kind;
    std::uint32_t form_index{};
    std::size_t condition{std::numeric_limits<std::size_t>::max()}; // Nearest enclosing Condition source.
    std::vector<std::uint32_t> targets; // Change Group: destination population per population.
    // Avoid, Follow Surface and Form: the listed objects, in list order.
    struct Surface final {
      Uuid object;
      std::vector<const AnimationTrack*> placement_tracks;
      std::optional<SpatialMatrix> still; // Unanimated placement.
      Particle3DSurfaceSource source;
      std::shared_ptr<const Particle3DSurfaceGrid> last; // The grid of the step before.
      Particle3DFormObject form; // A Form's tables of the object.
    };
    std::vector<Surface> surfaces;
  };
  [[nodiscard]] std::optional<SpatialMatrix> placement(Source&,double frame);
  // A Form's targets over the step [start, end) in frames: its nested shapes in its own frame,
  // then each listed object with a table, poses relative to `origin`.
  [[nodiscard]] std::vector<Particle3DFormedTarget> form_targets(Source&,Particle3DFormOperation,SpatialPoint origin,
      double start,double end,std::size_t path_bytes);
  // One listed object over the step [start, end): its distance grid (shared while unchanged),
  // its poses relative to `origin` and the length of one object unit in artboard units. Null
  // without a surface or at zero scale. A new grid that does not fit what `path_bytes` leaves
  // after `new_grid_bytes` throws with a message naming the object and the operator `noun`.
  struct ReadSurface final {
    std::shared_ptr<const Particle3DSurfaceGrid> grid;
    std::shared_ptr<const Particle3DSurfacePose> pose; // A posed glTF model's step, else nullptr.
    SpatialMatrix start_from_world, end_from_world, world_from_start, world_from_end;
    float scale{1};
  };
  [[nodiscard]] std::optional<ReadSurface> read_surface(Source::Surface&,SpatialPoint origin,double start,double end,
      std::uint32_t resolution,std::string_view noun,std::size_t path_bytes,std::size_t& new_grid_bytes);
  // The artboard placement of `node` at `frame`: `still` while `tracks` (the enabled placement
  // tracks of the node and its ancestors) are empty.
  [[nodiscard]] std::optional<SpatialMatrix> placement(const Uuid& node,const std::vector<const AnimationTrack*>& tracks,
      std::optional<SpatialMatrix>& still,double frame);
  // The enabled placement tracks of `node` and its ancestors.
  [[nodiscard]] std::vector<const AnimationTrack*> placement_tracks(const Uuid& node) const;
  const Document& document_;
  double fps_{};
  std::vector<Source> sources_;
  std::optional<Document> placed_;
  std::vector<AnimationSample> samples_;
  std::vector<Uuid> changed_;
  std::unique_ptr<Particle3DShapeCapture> capture_; // Evaluated Follow Path branches and avoided or followed Solids.
  bool turns_{};
  bool grid_flows_{};
  bool avoids_{};
  std::uint32_t forms_{}; // Form operators of the system (each one's form_index is its place).
  std::vector<std::uint32_t> recorded_; // Per source: one plus its step condition index.
};
}
