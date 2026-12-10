#pragma once
#include "vecto/core/selection_object.hpp"
#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/layout_intent.hpp"
#include "vecto/core/recording_cleanup.hpp"
#include "vecto/core/perspective_intent.hpp"
#include "vecto/core/pattern_intent.hpp"
#include "vecto/core/live_paint.hpp"
#include "vecto/core/editorial_intent.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/dimension.hpp"
#include "vecto/core/particles_3d.hpp"
#include <cmath>

namespace vecto::core {
enum class FilterLayerMode : std::uint8_t { combined, per_object };
enum class RecordingOverlayKind : std::uint8_t { cursor, clicks };
struct RecordingOverlayIntent final {
  Uuid video; // Explicit clip instance, never discovered through siblings.
  RecordingOverlayKind kind{};
  Point hotspot{};
  double click_duration{0.35};
  RecordingCleanup cleanup{};
  friend bool operator==(const RecordingOverlayIntent&, const RecordingOverlayIntent&) = default;
};
inline bool valid_recording_overlay(const RecordingOverlayIntent& v) {
  return is_uuid_v7(v.video.text()) && (v.kind == RecordingOverlayKind::cursor || v.kind == RecordingOverlayKind::clicks) &&
      std::isfinite(v.hotspot.x) && std::isfinite(v.hotspot.y) && std::abs(v.hotspot.x) <= 100000 &&
      std::abs(v.hotspot.y) <= 100000 && std::isfinite(v.click_duration) && v.click_duration >= 0.01 && v.click_duration <= 5 &&
      valid_recording_cleanup(v.cleanup) && (v.kind == RecordingOverlayKind::cursor || v.cleanup == RecordingCleanup{});
}
template <class V> requires std::same_as<std::remove_const_t<V>, RecordingOverlayIntent>
match_const_t<V, double>* recording_parameter(V& v, std::string_view property) {
  if (property == "recording.hotspot_x" && v.kind == RecordingOverlayKind::cursor) return &v.hotspot.x;
  if (property == "recording.hotspot_y" && v.kind == RecordingOverlayKind::cursor) return &v.hotspot.y;
  if (property == "recording.click_duration" && v.kind == RecordingOverlayKind::clicks) return &v.click_duration;
  if (v.kind == RecordingOverlayKind::cursor)
    if (const auto* spec = recording_number_spec(property); spec && recording_has_operation(v.cleanup, spec->operation))
      return &(v.cleanup.*spec->member);
  return nullptr;
}
template <class V> requires std::same_as<std::remove_const_t<V>, RecordingOverlayIntent>
match_const_t<V, bool>* recording_boolean(V& v, std::string_view property) {
  if (v.kind != RecordingOverlayKind::cursor) return nullptr;
  if (property == "recording.cleanup.enabled") return &v.cleanup.enabled;
  if (property == "recording.jitter.enabled" && recording_has_operation(v.cleanup, RecordingCleanupKind::jitter)) return &v.cleanup.jitter_enabled;
  if (property == "recording.smooth.enabled" && recording_has_operation(v.cleanup, RecordingCleanupKind::smooth)) return &v.cleanup.smooth_enabled;
  return nullptr;
}
// Blend Math of a group's contents (PASS-001): Document follows the document's blend
// space; Linear evaluates the children's blend formulas on linear working channels, so
// Multiply render passes multiply light. Normal, Add and coverage are linear in both.
enum class GroupBlendMath : std::uint8_t { document, linear };
[[nodiscard]] constexpr std::string_view group_blend_math_name(GroupBlendMath value) noexcept {
  return value == GroupBlendMath::linear ? "linear" : value == GroupBlendMath::document ? "document" : "";
}
[[nodiscard]] constexpr std::optional<GroupBlendMath> parse_group_blend_math(std::string_view name) noexcept {
  if (name == "document") return GroupBlendMath::document;
  if (name == "linear") return GroupBlendMath::linear;
  return std::nullopt;
}
inline constexpr std::string_view kGroupBlendMath = "group.blend_math";
struct GroupIntent final : VectoObjectIntent {
  std::optional<Particle3DIntent> particles_3d;
  std::optional<SelectionObjectIntent> selection_object;
  std::optional<DimensionIntent> dimension;
  // Layout and Filter Layer retain ordinary hierarchy container semantics.
  std::optional<LayoutIntent> layout;
  std::vector<FieldAssignment> layout_fields;
  std::optional<FilterLayerMode> filter_layer;
  std::int64_t filter_layer_reach{-1}; // -1: all preceding siblings; 0: children only.
  std::optional<RecordingOverlayIntent> recording;
  std::optional<PerspectiveIntent> perspective;
  // Pattern: nested children are one tile repeated on a lattice.
  std::optional<PatternIntent> pattern;
  // Live Paint: nested children are line art; fills paint the faces they enclose.
  std::optional<LivePaintIntent> live_paint;
  std::optional<EditorialContainer> editorial;
  std::optional<ArtboardCompositionIntent> composition;
  // Cameras share hierarchy identity/history, but never produce source geometry.
  std::optional<CameraIntent> camera;
  std::optional<AlembicReferenceIntent> alembic;
  std::optional<AlembicProxy> alembic_proxy;
  std::optional<GltfProxy> gltf_proxy;
  // Drawing Layer: direct children are drawings selected per frame by exposure.
  std::optional<DrawingSheetIntent> drawing_sheet;
  // Bone: rig transform whose non-bone children are rigid cutout artwork.
  std::optional<BoneIntent> bone;
  // Viewport-only rig shape; drawn for plain Nulls only (plain_null).
  NullDisplayIntent null_display{};
  GroupBlendMath blend_math{GroupBlendMath::document};
  GroupIntent() : VectoObjectIntent("Null") { blend_mode = BlendMode::pass_through; }
  friend bool operator==(const GroupIntent&, const GroupIntent&) = default;
};
// Groups with a Field list: Layout targets, and a 3D particle Condition's Field test (4.3).
[[nodiscard]] inline bool group_owns_fields(const GroupIntent& group) noexcept {
  return group.layout.has_value() || (group.particles_3d &&
      (group.particles_3d->role == Particle3DRole::condition || group.particles_3d->role == Particle3DRole::kill));
}
inline bool valid_particles_3d_group(const GroupIntent& g) noexcept {
  return !g.particles_3d || (valid_particles_3d(*g.particles_3d) && !g.layout && !g.filter_layer &&
      !g.recording && !g.perspective && !g.editorial && !g.composition && !g.camera && !g.pattern &&
      !g.live_paint && !g.alembic && !g.drawing_sheet && !g.bone && !g.dimension && !g.selection_object);
}
inline bool valid_drawing_group(const GroupIntent& value) noexcept {
  return !value.drawing_sheet || (valid_drawing_sheet(*value.drawing_sheet) && !value.layout && !value.filter_layer &&
      !value.recording && !value.perspective && !value.editorial && !value.composition && !value.camera && !value.pattern);
}
inline bool valid_filter_layer_group(const GroupIntent& value) noexcept {
  return !value.filter_layer || ((*value.filter_layer == FilterLayerMode::combined ||
      *value.filter_layer == FilterLayerMode::per_object) && value.filter_layer_reach >= -1 && value.filter_layer_reach <= 9999);
}
// Game Character (GAME-004, D10): the defined characters an export accepts as the root are
// plain Groups and Bones.
inline bool game_character_root_kind(const GroupIntent& g) noexcept {
  return !g.camera && !g.particles_3d && !g.drawing_sheet && !g.layout && !g.filter_layer && !g.recording &&
      !g.perspective && !g.pattern && !g.live_paint && !g.editorial && !g.composition && !g.alembic &&
      !g.alembic_proxy && !g.gltf_proxy && !g.dimension && !g.selection_object;
}
inline bool valid_bone_group(const GroupIntent& value) noexcept {
  return !value.bone || (valid_bone(*value.bone) && !value.drawing_sheet && !value.layout && !value.filter_layer &&
      !value.recording && !value.perspective && !value.editorial && !value.composition && !value.camera && !value.pattern);
}
inline bool valid_composition_group(const GroupIntent& value) noexcept {
  return !value.composition || (valid_composition(*value.composition) && value.children.empty() &&
      !value.layout && !value.filter_layer && !value.recording && !value.perspective && !value.editorial && !value.camera &&
      !value.pattern);
}
inline bool valid_live_paint_group(const GroupIntent& value) noexcept {
  return !value.live_paint || (valid_live_paint(*value.live_paint) && !value.layout && !value.filter_layer &&
      !value.recording && !value.perspective && !value.editorial && !value.composition && !value.camera &&
      !value.alembic && !value.drawing_sheet && !value.bone && !value.pattern);
}
inline bool valid_pattern_group(const GroupIntent& value) noexcept {
  return !value.pattern || (valid_pattern(*value.pattern) && !value.layout && !value.filter_layer && !value.recording &&
      !value.perspective && !value.editorial && !value.composition && !value.camera && !value.alembic &&
      !value.drawing_sheet && !value.bone);
}
} // namespace vecto::core
