#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/particle_evaluation.hpp"

namespace vecto::core {
struct GraphParticleRecipe;
struct SpatialLens;
inline constexpr std::size_t kParticleRenderBudget = 1024ULL * 1024 * 1024;
// Solid paint stays in the shared birth template even when every particle has a
// different age/color. Apply this small disposable value at each paint operation,
// before layer blending; it is not a post-composite opacity or color filter.
struct ParticlePaint final {
  double opacity{1}, hue{}, saturation{}, lightness{};
  Color color{255,255,255,255};
  bool operator==(const ParticlePaint&) const = default;
};
[[nodiscard]] Color particle_paint_color(const DrawItem&, Color);
[[nodiscard]] Color particle_paint_color(const ParticlePaint&, Color);
// Offline vector adapters can expand the compact paint into their ordinary
// per-entry representation; viewport/publication code keeps it shared.
void materialize_particle_paint(DrawItem&);
[[nodiscard]] inline double particle_paint_opacity(const DrawItem& item) noexcept {
  return item.particle_paint ? item.particle_paint->opacity : 1;
}
// Disposable per-particle projection data. Positions are artboard document units,
// X right/Y down/Z away; velocity is metric and used only as a direction here.
// source_to_particle removes the unprojected instance pose.
// It does not retain, or apply, the moving generator's hierarchy transform.
struct ParticleSpatialPose final {
  SpatialPoint position, velocity;
  AffineTransform source_to_particle;
  double scale{1}, rotation{};
  ParticleOrientation orientation{ParticleOrientation::world};
};

[[nodiscard]] SpatialMatrix particle_source_to_view(
    const ParticleSpatialPose&, const CameraView&) noexcept;
// Aggregate publication accounting reuses the playback shared-resource ledger.
[[nodiscard]] std::size_t particle_scene_retained_bytes(const EvaluatedScene&);
[[nodiscard]] std::size_t particle_artwork_retained_bytes(const std::vector<DrawItem>&);
// Capture this from the birth-time sampled document when preparing a default
// prototype; the output fallback uses it too when only circle_radius is supplied.
[[nodiscard]] std::shared_ptr<const std::vector<DrawItem>> particle_circle_items(
    const Document&, const Uuid& owner, double radius);

// One interactive draw item for a run of planar particles drawn from solid birth
// templates. Per-instance data replaces a full DrawItem per particle; Final quality
// and consumers that need members (deformers, generators, references, picking)
// expand it to exactly the items the unbatched path publishes.
struct ParticleInstance final {
  AffineTransform placement; // artboard world placement, a similarity
  std::uint32_t instance_index{}, member_index{};
  std::uint32_t template_index{}; // into ParticleInstanceBatch::templates
  std::optional<ParticlePaint> paint;
};
struct ParticleBatchTemplate final {
  std::shared_ptr<const std::vector<DrawItem>> artwork; // prototype-local birth template
  Uuid prototype_source; // source for template items without their own
  Rect visual_bounds; // template frame, union of artwork visual bounds
};
struct ParticleInstanceBatch final {
  // Mixed prototypes share one batch; painter order is the instance order.
  std::vector<ParticleBatchTemplate> templates;
  Uuid artboard;
  TransformIntent artboard_transform;
  std::uint32_t member_count{};
  std::vector<ParticleInstance> instances;
  // Spatial camera-facing populations: one unprojected pose per instance. The
  // projected batch maps instances to output-world placements, far to near,
  // and keeps its unprojected source for reprojection and member expansion.
  std::vector<ParticleSpatialPose> poses;
  std::shared_ptr<const ParticleInstanceBatch> source;
  Rect source_bounds;
  std::vector<SpatialPoint> positions; // projected batches: board XYZ per instance
  // Projected batches seen through a camera with lens distortion: its lens in output-world pixels
  // (camera_lens.hpp; the renderer redistorts the batch like the camera's cards; TRACK-004).
  std::shared_ptr<const SpatialLens> lens;
};
// A projected camera-facing batch is 3D content for viewport navigation and framing.
[[nodiscard]] inline bool spatial_particle_batch(const DrawItem& item) noexcept;
// Board XYZ of the topmost member under an output-world point, else the nearest member.
[[nodiscard]] std::optional<SpatialPoint> particle_batch_pivot(const DrawItem& item, Point world);
// Replaces a spatial batch with its camera projection; false when the camera
// cannot project it as camera-facing planes (the caller keeps the source).
bool project_particle_batch(DrawItem& batch, const CameraView& camera, AffineTransform board_to_world);
// Projects a spatial batch item through its board's output camera; false when the
// item is not a spatial batch. A missing camera yields a stable empty projection.
bool project_spatial_particle_batch(const Document&, DrawItem& batch);
// Restores the unprojected spatial batch published by evaluation.
void restore_particle_batch(DrawItem& batch);
// Appends the published members of a batch item in painter order.
void append_particle_instances(const DrawItem& batch, std::vector<DrawItem>& output);
// Member item for one instance and template item, inheriting hierarchy state
// (scopes, selections, visibility, staleness) accumulated on the batch item.
[[nodiscard]] DrawItem particle_instance_item(const DrawItem& batch, const ParticleInstance&,
                                              const DrawItem& template_item);
// Replaces batch items with their members in place; false when none were present.
bool expand_particle_batches(std::vector<DrawItem>& items);
inline bool spatial_particle_batch(const DrawItem& item) noexcept {
  return item.particle_batch && item.particle_batch->source;
}

struct ParticleDrawOutput final {
  std::vector<DrawItem> items;
  std::optional<std::string> warning;
  std::size_t retained_bytes{};
  bool complete{true};
};
// document is already sampled at display time; the immutable frame supplies solved
// poses/scales and birth templates. Graph appearance uses frame.time (simulation
// seconds). Failure rejects the whole population.
[[nodiscard]] ParticleDrawOutput particle_draw_items(
    const Document&, const GenerateModifierIntent&, const ParticleFrame&,
    const Uuid& owner, bool paint_visible, const GraphParticleRecipe* recipe = nullptr,
    bool batch_instances = false);
} // namespace vecto::core
