#include "vecto/core/particle_output.hpp"
#include "vecto/core/camera_lens.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
SpatialMatrix particle_source_to_view(const ParticleSpatialPose& pose,
                                      const CameraView& camera) noexcept {
  SpatialMatrix basis;
  double angle = pose.rotation;
  if (pose.orientation != ParticleOrientation::world) {
    // Billboard X/Y follow the camera's rigid axes, independently for each plane.
    // Recompute this from the requested camera, including editor-only navigation.
    if (const auto camera_to_world = inverse(camera.world_to_view)) {
      basis = *camera_to_world;
      basis.m[3] = basis.m[7] = basis.m[11] = 0;
    }
    if (pose.orientation == ParticleOrientation::velocity) {
      const auto& m = camera.world_to_view.m;
      const double x = m[0]*pose.velocity.x + m[1]*pose.velocity.y + m[2]*pose.velocity.z;
      const double y = m[4]*pose.velocity.x + m[5]*pose.velocity.y + m[6]*pose.velocity.z;
      // Zero or view-parallel velocity has a stable camera-facing orientation.
      if (std::hypot(x, y) > 1e-12) angle += std::atan2(y, x);
    }
  }
  const double c = std::cos(angle)*pose.scale, s = std::sin(angle)*pose.scale;
  auto plane = compose(basis, spatial_matrix(AffineTransform{c, s, -s, c, 0, 0}));
  plane.m[3] = pose.position.x;
  plane.m[7] = pose.position.y;
  plane.m[11] = pose.position.z;
  return compose(camera.world_to_view, compose(plane, spatial_matrix(pose.source_to_particle)));
}

bool project_particle_batch(DrawItem& item, const CameraView& camera, AffineTransform board_to_world) {
  if (!item.particle_batch) return false;
  const auto& current = *item.particle_batch;
  const auto source = current.source ? current.source : item.particle_batch;
  if (source->poses.size() != source->instances.size()) return false;
  double extent = 1;
  for (const auto& entry : source->templates) {
    const auto& frame = entry.visual_bounds;
    extent = std::max({extent, std::abs(frame.x), std::abs(frame.y),
        std::abs(frame.x + frame.width), std::abs(frame.y + frame.height)});
  }
  struct Entry final { double depth{}; AffineTransform placement; bool visible{}, affine{true}; };
  std::vector<Entry> entries(source->instances.size());
  const auto to_world = projective(board_to_world);
  const auto count = entries.size();
  constexpr std::size_t grain = 4096;
  parallel_work((count + grain - 1) / grain, count * 16, [&](std::size_t task) {
    for (auto index = task * grain; index < std::min(count, (task + 1) * grain); ++index) {
      const auto& pose = source->poses[index];
      auto& entry = entries[index];
      entry.depth = camera.world_to_view.map(pose.position).z;
      if (camera.clip_depth && (entry.depth < camera.near_depth() || entry.depth > camera.far_depth())) continue;
      // Camera-facing planes keep a constant w: the projection is a similarity.
      const auto mapped = compose(compose(to_world, camera.project(particle_source_to_view(pose, camera))),
                                  projective(source->instances[index].placement));
      const auto& c = mapped.coefficients;
      if (!(std::abs(c[8]) > 0) || (std::abs(c[6]) + std::abs(c[7])) * extent > 1e-6 * std::abs(c[8])) {
        entry.affine = false; continue;
      }
      entry.placement = {c[0]/c[8], c[3]/c[8], c[1]/c[8], c[4]/c[8], c[2]/c[8], c[5]/c[8]};
      entry.visible = true;
    }
  });
  if (std::ranges::any_of(entries, [](const auto& entry) { return !entry.affine; })) return false;
  std::vector<std::size_t> order;
  order.reserve(count);
  for (std::size_t index = 0; index < count; ++index) if (entries[index].visible) order.push_back(index);
  // Painter order: farthest plane first; equal depths keep their birth order.
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return entries[a].depth > entries[b].depth; });
  auto projected = std::make_shared<ParticleInstanceBatch>();
  projected->templates = source->templates;
  projected->artboard = source->artboard; projected->artboard_transform = source->artboard_transform;
  projected->member_count = source->member_count;
  projected->source = source;
  projected->source_bounds = current.source ? current.source_bounds : item.visual_bounds;
  projected->instances.reserve(order.size());
  projected->positions.reserve(order.size());
  std::optional<Rect> bounds;
  for (const auto index : order) {
    auto instance = source->instances[index];
    instance.placement = entries[index].placement;
    if (const auto& frame = source->templates[instance.template_index].visual_bounds; !frame.empty()) {
      const auto box = transformed_bounds(frame, instance.placement);
      bounds = bounds ? united(*bounds, box) : box;
    }
    projected->instances.push_back(std::move(instance));
    projected->positions.push_back(source->poses[index].position);
  }
  // Through a lens camera the batch is drawn redistorted (renderer), so its bounds hold the distorted
  // region as well (culling and damage), as a card's do.
  projected->lens = spatial_lens(camera, board_to_world);
  auto drawn = bounds.value_or(Rect{});
  if (projected->lens && !drawn.empty()) drawn = united(drawn, projected->lens->distorted_bounds(drawn));
  item.particle_batch = std::move(projected);
  item.local_bounds = item.transformed_bounds = item.visual_bounds = drawn;
  return true;
}

bool project_spatial_particle_batch(const Document& document, DrawItem& item) {
  if (!item.particle_batch || item.particle_batch->poses.empty()) return false;
  const auto* board = document.find_artboard(item.artboard_owner);
  std::string error;
  const auto camera = board ? output_camera_view(document, *board, &error) : std::nullopt;
  if (!camera) { item.local_bounds = item.transformed_bounds = item.visual_bounds = {}; return true; }
  (void)project_particle_batch(item, *camera, affine_from(board->transform));
  return true;
}

std::optional<SpatialPoint> particle_batch_pivot(const DrawItem& item, Point world) {
  if (!spatial_particle_batch(item)) return {};
  const auto& batch = *item.particle_batch;
  // A redistorted batch is hit where it is drawn: its ideal point (the camera's lens undone).
  if (batch.lens) {
    const auto ideal = batch.lens->undistort(world);
    if (!ideal) return {};
    world = *ideal;
  }
  std::optional<std::size_t> best;
  double nearest = std::numeric_limits<double>::infinity();
  for (std::size_t index = batch.instances.size(); index-- > 0;) {
    const auto& instance = batch.instances[index];
    const auto box = transformed_bounds(batch.templates[instance.template_index].visual_bounds, instance.placement);
    if (world.x >= box.x && world.y >= box.y && world.x <= box.x + box.width && world.y <= box.y + box.height) {
      best = index; break; // painter order: last drawn is topmost
    }
    const auto center = transform_point(instance.placement, {});
    if (const double distance = std::hypot(center.x - world.x, center.y - world.y); distance < nearest) {
      nearest = distance; best = index;
    }
  }
  if (!best || *best >= batch.positions.size()) return {};
  return batch.positions[*best];
}

void restore_particle_batch(DrawItem& item) {
  if (!item.particle_batch || !item.particle_batch->source) return;
  const auto bounds = item.particle_batch->source_bounds;
  item.particle_batch = item.particle_batch->source;
  item.local_bounds = item.transformed_bounds = item.visual_bounds = bounds;
}
} // namespace vecto::core
