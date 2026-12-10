#include "path_field_data.hpp"

#include "curve_reference.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
// Beyond this a curve keeps the CPU map: its mesh alone would outweigh the raster.
constexpr std::size_t kMaximumGpuPieces = 100000;
// Finer than a Path Field's Influence (0.2): directions show flattening long before distances do.
constexpr double kCurveDataTolerance = 0.05;

Point linear(const AffineTransform& m, Point value) noexcept {
  return {m.a * value.x + m.c * value.y, m.b * value.x + m.d * value.y};
}
Point unit(Point value, Point fallback) noexcept {
  const double length = std::hypot(value.x, value.y);
  return length > 0.0 ? Point{value.x / length, value.y / length} : fallback;
}
Point lerp(Point a, Point b, double t) noexcept {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
PathFieldValue from_scalar(double value, double weight) noexcept {
  return {value, {value, value}, weight};
}
PathFieldValue from_vector(Point vector, ObjectFieldComponent component, double weight) noexcept {
  using C = ObjectFieldComponent;
  switch (component) {
    case C::x: return from_scalar(vector.x, weight);
    case C::y: return from_scalar(vector.y, weight);
    case C::length: return from_scalar(std::hypot(vector.x, vector.y), weight);
    case C::angle:
      return from_scalar(std::atan2(vector.y, vector.x) * 180.0 / std::numbers::pi, weight);
    case C::whole: break;
  }
  return {std::hypot(vector.x, vector.y), vector, weight};
}
}  // namespace

std::shared_ptr<const PreparedPathField> PreparedPathField::prepare(const EvalContext& eval,
    const Document& document, const FieldIntent& field, AffineTransform owner_to_world,
    AffineTransform world_to_owner) {
  if (!field.path_reference) return nullptr;
  const auto path = path_field_curve_reference(eval, document, *field.path_reference);
  if (!path) return nullptr;
  auto result = from_path(*path, field, owner_to_world, world_to_owner);
  if (!result && field.path_data.output == PathFieldOutput::signed_region)
    eval.warn("Path Field: Signed Inside/Outside needs a source with closed regions");
  return result;
}

std::shared_ptr<const PreparedPathField> PreparedPathField::from_path(const CanonicalPath& path,
    const FieldIntent& field, AffineTransform owner_to_world, AffineTransform world_to_owner) {
  // Only Inside/Outside reads regions: every other Output sees the curve as drawn, so
  // Closed never adds an edge an open path does not have.
  const bool regions = field.path_data.output == PathFieldOutput::signed_region;
  auto result = std::make_shared<PreparedPathField>();
  result->reference_ = field_reference::build_reference(path, {}, regions, regions && field.path_closed,
      kCurveDataTolerance, true);
  const double total = result->reference_.total_length();
  if (!(total > 0.0)) return nullptr;
  if (regions && !result->reference_.has_regions()) return nullptr;
  result->regions_only_ = regions && !result->reference_.all_regions();
  result->data_ = field.path_data;
  result->owner_to_world_ = owner_to_world;
  result->world_to_owner_ = world_to_owner;
  result->radius_ = field.path_radius;
  result->low_ = (field.path_start - field.path_offset) * total;
  result->high_ = (field.path_end - field.path_offset) * total;
  return result;
}

std::shared_ptr<const PreparedPathField> PreparedPathField::prepare_influence(const EvalContext& eval,
    const Document& document, const FieldIntent& field, AffineTransform owner_to_world,
    AffineTransform world_to_owner) {
  if (!field.path_reference) return nullptr;
  const auto path = path_field_curve_reference(eval, document, *field.path_reference);
  if (!path) return nullptr;
  auto result = std::make_shared<PreparedPathField>();
  const bool closed = field.path_closed;
  result->reference_ = field_reference::build_reference(*path, {}, closed, closed, kCurveDataTolerance, true);
  const double total = result->reference_.total_length();
  if (!(total > 0.0) || (result->reference_.has_regions() && !result->reference_.all_regions())) return nullptr;
  result->data_ = field.path_data;
  result->data_.output = PathFieldOutput::influence;
  result->data_.inner_radius = 0.0;  // Influence fades across its whole Radius.
  result->owner_to_world_ = owner_to_world;
  result->world_to_owner_ = world_to_owner;
  result->radius_ = field.path_radius;
  result->low_ = 0.0;
  result->high_ = total;
  result->influence_regions_ = result->reference_.has_regions();
  return result;
}

Point PreparedPathField::world_of(Point owner_point) const noexcept {
  return transform_point(owner_to_world_, owner_point);
}

std::optional<PathFieldValue> PreparedPathField::sample(Point owner_point) const noexcept {
  return sample_world(world_of(owner_point));
}

std::optional<PathFieldValue> PreparedPathField::sample_world(Point world, double height,
    std::optional<PathFieldReach> driven) const noexcept {
  const double radius = driven ? driven->radius : radius_;
  const double inner = driven ? driven->inner : data_.inner_radius;
  // Radius bounds the search as well as the fade: past it nothing is read.
  auto hit = reference_.closest(world, radius, regions_only_, low_, high_);
  if (!std::isfinite(hit.distance_squared)) return std::nullopt;
  // A flattened piece's nearest point is square to its chord, not to the curve. Slide it along
  // the exact tangent so directions read the curve; corners and ends stay where they are.
  Point away{world.x - hit.point.x, world.y - hit.point.y};
  const double unrefined = std::sqrt(hit.distance_squared);
  if (!hit.end && hit.length > low_ && hit.length < high_) {
    const double slide = std::clamp(away.x * hit.tangent.x + away.y * hit.tangent.y, -0.1 * unrefined, 0.1 * unrefined);
    hit.point.x += hit.tangent.x * slide;
    hit.point.y += hit.tangent.y * slide;
    hit.length += slide;
    away = {world.x - hit.point.x, world.y - hit.point.y};
  }
  const double plane_distance = std::hypot(away.x, away.y);
  const double reach = height == 0.0 ? plane_distance : std::hypot(plane_distance, height);
  const double weight = path_field_weight(reach, inner, radius);
  if (!(weight > 0.0)) return std::nullopt;
  const bool local = data_.space == ObjectFieldSpace::local;
  const auto in_space = [&](Point vector) { return local ? linear(world_to_owner_, vector) : vector; };
  using O = PathFieldOutput;
  switch (data_.output) {
    case O::influence: return from_scalar(weight, weight);
    case O::distance: return from_scalar(plane_distance, weight);
    case O::signed_side: {
      // Both pieces of a corner agree on the side of a point in its outer fan.
      const double side = hit.tangent.x * away.y - hit.tangent.y * away.x;
      return from_scalar(side < 0.0 ? -plane_distance : plane_distance, weight);
    }
    case O::signed_region:
      return from_scalar(reference_.inside(world) ? -plane_distance : plane_distance, weight);
    case O::progress: {
      const double span = high_ - low_;
      return from_scalar(span > 0.0 ? std::clamp((hit.length - low_) / span, 0.0, 1.0) : 0.0, weight);
    }
    case O::arc_length: return from_scalar(std::max(0.0, hit.length - low_), weight);
    case O::tangent:
      return from_vector(unit(in_space(hit.tangent), hit.tangent), data_.component, weight);
    case O::normal: {
      const auto tangent = unit(in_space(hit.tangent), hit.tangent);
      return from_vector({-tangent.y, tangent.x}, data_.component, weight);
    }
    case O::toward_direction:
      return from_vector(unit(in_space({-away.x, -away.y}), {}), data_.component, weight);
    case O::toward_vector: return from_vector(in_space({-away.x, -away.y}), data_.component, weight);
    case O::nearest_position:
      return from_vector(local ? transform_point(world_to_owner_, hit.point) : hit.point, data_.component, weight);
  }
  return std::nullopt;
}

double PreparedPathField::signal(double native) const noexcept {
  if (!std::isfinite(native)) return 0.0;
  const double extent = data_.input_high - data_.input_low;
  if (std::abs(extent) < 1e-12) return native >= data_.input_low ? 1.0 : 0.0;
  return std::clamp((native - data_.input_low) / extent, 0.0, 1.0);
}

std::shared_ptr<const EvaluatedPathFieldProgram> PreparedPathField::gpu_program() const {
  auto program = std::make_shared<EvaluatedPathFieldProgram>();
  program->data = data_;
  program->owner_to_world = owner_to_world_;
  program->radius = radius_;
  program->total_length = reference_.total_length();
  program->along_low = low_;
  program->along_high = high_;
  program->fill_rule = reference_.fill_rule();
  double offset{};
  for (const auto& contour : reference_.contours()) {
    const double from = offset;
    offset += contour.length;
    if ((data_.output == PathFieldOutput::signed_region || influence_regions_) && contour.closed)
      program->regions.push_back(contour.polygon);
    if (regions_only_ && !contour.closed) continue;
    for (std::size_t i = 0; i < contour.pieces.size(); ++i) {
      const auto& piece = contour.pieces[i];
      const double start = from + piece.start_length, end = start + piece.length;
      if (end < low_ || start > high_) continue;
      // Trim shortens the pieces it crosses, so the renderer sees only the live curve.
      const double first = std::max(0.0, (low_ - start) / piece.length);
      const double last = std::min(1.0, (high_ - start) / piece.length);
      const auto& ends = contour.tangents[i];
      program->pieces.push_back({lerp(piece.start, piece.end, first), lerp(piece.start, piece.end, last),
          unit(lerp(ends.start, ends.end, first), ends.start), unit(lerp(ends.start, ends.end, last), ends.end),
          start + piece.length * first, start + piece.length * last});
      if (program->pieces.size() > kMaximumGpuPieces) return nullptr;
    }
  }
  return program;
}

}  // namespace vecto::core
