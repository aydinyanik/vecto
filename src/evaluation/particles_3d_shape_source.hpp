#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <memory>
#include <span>
#include <vector>

namespace vecto::core {
class RectangleEvaluator;
struct DrawItem;
// The angle above which two mesh faces meet at a sharp edge, which Edges and Stroke read.
inline constexpr double kParticle3DSharpEdgeDegrees=30;
// Evaluates nested branches the direct outline reader does not cover (text, modifiers,
// generators, Booleans, layouts) through the shared branch capture. One per frame build.
class Particle3DShapeCapture final {
 public:
  Particle3DShapeCapture();
  ~Particle3DShapeCapture();
  Particle3DShapeCapture(const Particle3DShapeCapture&) = delete;
  Particle3DShapeCapture& operator=(const Particle3DShapeCapture&) = delete;
  [[nodiscard]] RectangleEvaluator& evaluator();
 private:
  std::unique_ptr<RectangleEvaluator> evaluator_;
};
// Where evaluated branches are captured: `authored` is the history's source document
// and `frame` the document frame the sampled document holds.
struct Particle3DShapeContext final {
  Particle3DShapeCapture* capture{};
  const Document* authored{};
  double frame{};
};
// Nodes whose sampled values shape a Shape-mode emitter's source: every descendant of
// `emitter` except nested particle objects, in hierarchy order, then the nodes evaluated
// branches reference (Effectors, Fields, path targets…) with their subtrees and ancestry.
[[nodiscard]] std::vector<Uuid> particle_3d_shape_owners(const Document&, const Uuid& emitter);
// True when a nested branch needs evaluation (anything but plain primitives, paths and
// groups), so the source reads evaluated geometry for that branch.
[[nodiscard]] bool particle_3d_shape_evaluated(const Document&, const Uuid& emitter);
// True when the evaluated sources change over time without keys on `owners`
// (procedural clocks such as Random Effector speed or text effector rates).
[[nodiscard]] bool particle_3d_shape_time_driven(const Document&, std::span<const Uuid> owners);
// The Shape-mode birth table of `emitter` as `document` holds it: its nested primitives
// and paths (through groups) read directly, other branches as evaluated geometry, each
// in its own plane below the emitter. Returns `previous` when the geometry inputs are
// unchanged, nullptr when there is no area (Fill) or length (Stroke). Throws when the
// table would exceed `maximum_bytes` or a branch cannot be a source. With `colors` every piece
// is captured and the table carries its paint colour at each entry corner (a Form's target).
// A nested 3D Spline reads as its curve while flat; off its plane Stroke follows it point by
// point in 3D and Fill reads nothing from it, because it has no inside.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_shape_source(const Document& document,
    const Uuid& emitter, Particle3DEmitFrom from, const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, const Particle3DShapeContext& context = {}, bool colors = false);
// A Form's point table (kind 5, 7.4) over the nested shapes of `owner` as `document` holds them:
// every path anchor point in path order, or with `centers` the area centroid of each nested
// shape's fill, each with its fill colour. Returns `previous` when unchanged, nullptr without a
// point. Throws when the table would exceed `maximum_bytes` or a branch cannot be a source.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_shape_points(const Document& document,
    const Uuid& owner, bool centers, const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, const Particle3DShapeContext& context = {});
// Object mode (4.2) over a picked plain 2D branch `root` (not a Solid): the Shape-mode table
// of `root` itself and what it nests, in `root`'s own frame (its own transform excluded; the
// run places that frame). Same contract as particle_3d_shape_source. With `inherit_color` every
// piece is captured and the table carries its paint colour at each entry corner.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_object_shape_source(const Document& document,
    const Uuid& root, Particle3DEmitFrom from, const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, const Particle3DShapeContext& context = {}, bool inherit_color = false);
// Nodes whose sampled values shape an Object source branch: `root`, its subtree (nested particle
// objects excluded) and what evaluated branches reference, as particle_3d_shape_owners.
[[nodiscard]] std::vector<Uuid> particle_3d_object_branch_owners(const Document&, const Uuid& root);
// True when `root` needs evaluation rather than a direct outline read.
[[nodiscard]] bool particle_3d_object_branch_evaluated(const Document&, const Uuid& root);
// `root`'s ancestors up to its outermost deformer parent enabled now or with an enabled
// Enabled track containing keys, through plain groups and other deformers (empty without
// one): an Object source samples these ancestors and births as their deformers draw it.
[[nodiscard]] std::vector<Uuid> particle_3d_object_deformers(const Document&, const Uuid& root);
// Final-quality evaluated items of the branch `id` at `context.frame` (the shared branch capture).
// Throws for simulated branches, failed captures and more than 1000000 path elements.
[[nodiscard]] std::vector<DrawItem> particle_3d_capture_branch(const Document&, const Uuid& id,
    const Particle3DShapeContext& context);
// The Follow Path table of `owner` as `document` holds it: its nested shapes (as for a
// Shape-mode emitter) flattened into segments in the owner's frame with their closest-point
// box hierarchy. A nested 3D Spline off its plane gives its curve point by point in 3D. Returns `previous` when the geometry inputs are unchanged, nullptr when
// there is no path. Throws when the table would exceed `maximum_bytes` or a branch cannot
// be a source.
// A Path Field's table: `object`'s own shapes in its local frame with `stretch` applied to their
// XY, closed when `closed`, with arc fractions (words 4 and 5 of the header). A 3D Spline off
// its plane keeps its points' local Z, carried along `depth` (SpatialPathFrame::depth).
[[nodiscard]] std::shared_ptr<const Particle3DPath> particle_3d_field_path_source(const Document& document,
    const Uuid& object, const std::array<double,4>& stretch, const std::array<double,3>& depth, bool closed,
    const std::shared_ptr<const Particle3DPath>& previous, std::size_t maximum_bytes,
    const Particle3DShapeContext& context = {});
[[nodiscard]] std::shared_ptr<const Particle3DPath> particle_3d_path_source(const Document& document,
    const Uuid& owner, const std::shared_ptr<const Particle3DPath>& previous, std::size_t maximum_bytes,
    const Particle3DShapeContext& context = {});
// The artwork of the Sprite object `sprite` (8.3) as `document` holds it: one evaluated
// scene per enabled, visible direct child, top row first. nullptr without visible artwork.
// Throws when a child cannot be captured (simulated objects) or exceeds the element budget.
[[nodiscard]] std::shared_ptr<const Particle3DSprite> particle_3d_sprite_source(const Document& document,
    const Uuid& sprite, const Particle3DShapeContext& context = {});
} // namespace vecto::core
