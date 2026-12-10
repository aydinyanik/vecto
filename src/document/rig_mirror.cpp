#include "vecto/core/rig_mirror.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"

#include <array>
#include <cctype>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kDegrees = 180.0 / std::numbers::pi;

Point unit(double degrees) noexcept { return {std::cos(degrees / kDegrees), std::sin(degrees / kDegrees)}; }

bool separator(char c) noexcept { return c == ' ' || c == '_' || c == '.' || c == '-'; }

// The other side of a side token, matching its case; empty when it is not one.
std::string other_side(std::string_view token) {
  std::string lower;
  for (const char c : token) lower.push_back(char(std::tolower(static_cast<unsigned char>(c))));
  const auto swapped = lower == "l" ? "r" : lower == "r" ? "l" : lower == "left" ? "right" : lower == "right" ? "left" : "";
  std::string result = swapped;
  if (result.empty()) return result;
  const bool upper = std::ranges::all_of(token, [](char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; });
  if (upper) for (auto& c : result) c = char(std::toupper(static_cast<unsigned char>(c)));
  else if (std::isupper(static_cast<unsigned char>(token.front()))) result.front() = char(std::toupper(static_cast<unsigned char>(result.front())));
  return result;
}
}  // namespace

Point reflect_vector(const RigReflection& reflection, Point v) noexcept {
  const auto u = unit(reflection.angle);
  const double along = 2 * (v.x * u.x + v.y * u.y);
  return {along * u.x - v.x, along * u.y - v.y};
}

Point reflect_point(const RigReflection& reflection, Point p) noexcept {
  const auto v = reflect_vector(reflection, {p.x - reflection.centre.x, p.y - reflection.centre.y});
  return {reflection.centre.x + v.x, reflection.centre.y + v.y};
}

std::optional<RigReflection> parent_reflection(const AffineTransform& parent_world, Point world_centre) {
  const auto inverse_parent = inverse(parent_world);
  if (!inverse_parent) return std::nullopt;
  const auto& m = *inverse_parent;
  // World vertical in the parent's space (linear part only).
  const Point direction{m.c, m.d};
  if (std::hypot(direction.x, direction.y) < 1e-12) return std::nullopt;
  return RigReflection{transform_point(m, world_centre), std::atan2(direction.y, direction.x) * kDegrees};
}

std::string mirrored_side_name(std::string_view name) {
  std::string result;
  std::size_t start = 0;
  bool swapped = false;
  for (std::size_t i = 0; i <= name.size(); ++i) {
    if (i < name.size() && !separator(name[i])) continue;
    const auto token = name.substr(start, i - start);
    if (const auto other = other_side(token); !other.empty()) {
      result += other;
      swapped = true;
    } else {
      result += token;
    }
    if (i < name.size()) result.push_back(name[i]);
    start = i + 1;
  }
  return swapped ? result : std::string(name);
}

bool has_side_name(std::string_view name) { return mirrored_side_name(name) != name; }

bool rig_mirror_frame(const Document& document, const Uuid& id) { return document.find_group(id) != nullptr; }

void mirror_transform(TransformIntent& transform, const RigReflection& reflection, bool frame) {
  if (transform.affine) {
    // Q · L · S for frames (their contents reflect across X), Q · L for leaves.
    const auto u = unit(2 * reflection.angle);
    const AffineTransform q{u.x, u.y, u.y, -u.x, 0, 0};
    const auto c = reflection.centre;
    const auto shift = transform_point(q, c);
    AffineTransform reflect = q;
    reflect.tx = c.x - shift.x;
    reflect.ty = c.y - shift.y;
    auto local = compose(reflect, affine_from(transform));
    Point origin = transform.origin;
    if (frame) {
      local = compose(local, AffineTransform{1, 0, 0, -1, 0, 0});
      origin.y = -origin.y;
    }
    if (const auto value = decompose(local, origin)) {
      transform.position = value->position;
      transform.rotation = value->rotation;
      transform.scale = value->scale;
      transform.origin = value->origin;
      transform.affine = value->affine;
    }
    return;
  }
  transform.position = reflect_point(reflection, transform.position);
  transform.rotation = 2 * reflection.angle - transform.rotation;
  if (frame) transform.origin.y = -transform.origin.y;
  else transform.scale.y = -transform.scale.y;
}

double mirror_transform_channel(std::string_view property, double value, double other, const RigReflection& reflection,
                                bool frame) {
  if (property == kTransformPositionX) return reflect_point(reflection, {value, other}).x;
  if (property == kTransformPositionY) return reflect_point(reflection, {other, value}).y;
  if (property == kTransformRotation) return 2 * reflection.angle - value;
  if (property == kTransformScaleY && !frame) return -value;
  if (property == kTransformOriginY && frame) return -value;
  return value;
}

bool rig_mirrored_channel(std::string_view property) noexcept {
  return property == kTransformPositionX || property == kTransformPositionY || property == kTransformRotation ||
         property == kTransformScaleY || property == kTransformOriginY;
}

void mirror_transform_key(AnimationKey& key, std::string_view property, double other, const RigReflection& reflection,
                          bool frame) {
  auto* value = std::get_if<double>(&key.value);
  if (!value) return;
  *value = mirror_transform_channel(property, *value, other, reflection, frame);
  const bool position = property == kTransformPositionX || property == kTransformPositionY;
  // A position channel keeps its own axis when the line runs along (or across) it.
  const auto along = [&](double axis) { return std::abs(std::remainder(reflection.angle - axis, 180.0)) < 1e-9; };
  const double own = property == kTransformPositionX ? 0.0 : 90.0, cross = property == kTransformPositionX ? 90.0 : 0.0;
  const bool negated = property == kTransformRotation || (property == kTransformScaleY && !frame) ||
                       (property == kTransformOriginY && frame) || (position && along(cross));
  const bool kept = !negated && (!position || along(own));
  if (negated) {
    key.tangents.incoming = -key.tangents.incoming;
    key.tangents.outgoing = -key.tangents.outgoing;
    if (key.tangents.incoming_control) key.tangents.incoming_control->y = -key.tangents.incoming_control->y;
    if (key.tangents.outgoing_control) key.tangents.outgoing_control->y = -key.tangents.outgoing_control->y;
  } else if (!kept) {
    key.tangents = {};
  }
}

bool rig_mirrored_setting(std::string_view property) noexcept {
  return property == "bone.limit.min" || property == "bone.limit.max" || property.ends_with(".ik.end_offset") ||
         property.ends_with(".chain.gravity_angle");
}

void mirror_setting_key(AnimationKey& key, std::string_view property) {
  auto* value = std::get_if<double>(&key.value);
  if (!value || !rig_mirrored_setting(property)) return;
  *value = property.ends_with(".chain.gravity_angle") ? std::remainder(180 - *value, 360.0) : -*value;
  key.tangents.incoming = -key.tangents.incoming;
  key.tangents.outgoing = -key.tangents.outgoing;
  if (key.tangents.incoming_control) key.tangents.incoming_control->y = -key.tangents.incoming_control->y;
  if (key.tangents.outgoing_control) key.tangents.outgoing_control->y = -key.tangents.outgoing_control->y;
}

AnimationValue mirror_pose_delta(std::string_view property, const AnimationValue& delta, const AnimationValue& other,
                                 const RigReflection& reflection) {
  const auto* number = std::get_if<double>(&delta);
  if (!number) return delta;
  const double paired = std::holds_alternative<double>(other) ? std::get<double>(other) : 0.0;
  if (property == kTransformPositionX) return reflect_vector(reflection, {*number, paired}).x;
  if (property == kTransformPositionY) return reflect_vector(reflection, {paired, *number}).y;
  if (property == kTransformRotation) return -*number;
  return delta;
}

}  // namespace vecto::core
