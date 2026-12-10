#include "particles_3d_form_targets.hpp"
#include "particles_3d_object_source.hpp"
#include "vecto/core/image_intent.hpp"
#include <bit>
#include <cmath>
#include <vector>

namespace vecto::core {
namespace {
float word(const Particle3DShapeSource& table, std::size_t at) {
  return std::bit_cast<float>(table.words.at(at));
}
Particle3DObjectEmit object_emit(Particle3DFormOperation operation) noexcept {
  switch (operation) {
    case Particle3DFormOperation::surface:
    case Particle3DFormOperation::polygon_centers:
      return Particle3DObjectEmit::surface;
    case Particle3DFormOperation::edges:
      return Particle3DObjectEmit::edges;
    case Particle3DFormOperation::vertices_random:
    case Particle3DFormOperation::vertices_ordered:
    case Particle3DFormOperation::vertices_ordered_random:
      break;
  }
  return Particle3DObjectEmit::vertices;
}
} // namespace

int particle_3d_form_shape_kind(Particle3DFormOperation operation) noexcept {
  switch (operation) {
    case Particle3DFormOperation::surface: return 0;
    case Particle3DFormOperation::edges: return 1;
    case Particle3DFormOperation::polygon_centers: return 2;
    case Particle3DFormOperation::vertices_random:
    case Particle3DFormOperation::vertices_ordered:
    case Particle3DFormOperation::vertices_ordered_random:
      break;
  }
  return 3;
}

std::shared_ptr<const Particle3DShapeSource> particle_3d_form_shapes(const Document& document, const Uuid& form,
    Particle3DFormOperation operation, const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, const Particle3DShapeContext& context) {
  const auto kind = particle_3d_form_shape_kind(operation);
  if (kind >= 2)
    return particle_3d_shape_points(document, form, kind == 2, previous, maximum_bytes, context);
  const auto from = kind == 1 ? Particle3DEmitFrom::stroke : Particle3DEmitFrom::fill;
  return particle_3d_shape_source(document, form, from, previous, maximum_bytes, context, true);
}

float particle_3d_form_weight(const Particle3DShapeSource& table, Particle3DFormOperation operation, double scale) {
  const auto count = table.words.empty() ? 0U : table.words[0];
  const auto kind = table.words.size() > 1 ? table.words[1] : 0U;
  const bool by_area = operation == Particle3DFormOperation::surface;
  if (!by_area && operation != Particle3DFormOperation::edges)
    return float(count);
  double measure{};
  if (kind == 3) {
    // Each entry's reference area or length (word 6).
    for (std::size_t entry = 0; entry < count; ++entry)
      measure += word(table, kParticleObjectHeaderWords + kParticleObjectEntryWords * entry + 6);
  } else if (kind == 1) {
    measure = word(table, 7); // The total length.
  } else if (kind == 0) {
    for (std::size_t entry = 0; entry < count; ++entry) {
      const auto at = kParticleShapeHeaderWords + kParticleShapeEntryWords * entry + 2;
      double corner[3][3];
      for (int c = 0; c < 3; ++c)
        for (int k = 0; k < 3; ++k)
          corner[c][k] = word(table, at + std::size_t(3 * c + k));
      const double u[3]{corner[1][0] - corner[0][0], corner[1][1] - corner[0][1], corner[1][2] - corner[0][2]};
      const double v[3]{corner[2][0] - corner[0][0], corner[2][1] - corner[0][1], corner[2][2] - corner[0][2]};
      measure += .5 * std::hypot(u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]);
    }
  } else {
    return float(count);
  }
  const double weight = measure * (by_area ? scale * scale : scale);
  return std::isfinite(weight) && weight > 0 ? float(weight) : 0.f;
}

std::optional<Particle3DFormObject::Read> Particle3DFormObject::read(const Document& document, const Uuid& object,
    Particle3DFormOperation operation, double start, double end, double fps, std::size_t maximum_bytes,
    std::unique_ptr<Particle3DShapeCapture>& capture) {
  const auto emit = object_emit(operation);
  // Gaussian splat captures are not formed yet (particles-3d.md 14, F3D-2).
  if (const auto* image = document.raster.find_image(object); image && image->splat)
    return std::nullopt;
  if (particle_3d_object_model(document, object)) {
    auto table = particle_3d_object_source(document, object, emit, {}, true, maximum_bytes);
    if (!table)
      return std::nullopt;
    pose_ = particle_3d_object_pose(document, object, start, end, pose_);
    if (!pose_)
      return std::nullopt;
    return Read{std::move(table), pose_};
  }
  // A hidden object is still formed (7.4): it is read from a copy in which it and the ancestors
  // that hide it are shown, as Avoid and Follow Surface read their objects.
  std::optional<Document> shown;
  if (!document.effective_visibility(object)) {
    std::vector<Uuid> hidden;
    for (auto at = std::optional{object}; at; at = document.parent_of(*at))
      if (document.visibility_of(*at) == Visibility::off)
        hidden.push_back(*at);
    if (!hidden.empty()) {
      shown = document;
      if (!shown->set_visibility(hidden, Visibility::on))
        shown.reset();
    }
  }
  auto table = branch_.source(shown ? *shown : document, object, emit, {}, true, start, fps, maximum_bytes, capture);
  if (!table)
    return std::nullopt;
  branch_.last = table;
  const bool mesh = table->words.at(1) == 3U;
  return Read{std::move(table), mesh ? particle_3d_rigid_object_pose() : nullptr};
}
} // namespace vecto::core
