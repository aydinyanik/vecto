#include "vecto/core/document.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "replacement_validation.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_transform;

std::string_view default_name(PrimitiveKind kind) noexcept {
  return primitive_kind_name(kind);
}

void apply_defaults(PrimitiveIntent& value) noexcept {
  value.name = default_name(value.kind);
  switch (value.kind) {
    case PrimitiveKind::rectangle:
      value.width = 320.0;
      value.height = 240.0;
      break;
    case PrimitiveKind::circle:
      value.width = value.height = 240.0;
      break;
    case PrimitiveKind::arc:
    case PrimitiveKind::pie:
      value.radius = 120.0;
      value.start_angle = -90.0;
      value.sweep_angle = 90.0;
      break;
    case PrimitiveKind::star:
      value.point_count = 5;
      value.radius = 120.0;
      value.inner_radius = 60.0;
      break;
    case PrimitiveKind::polygon:
      value.point_count = 5;
      value.radius = 120.0;
      break;
    case PrimitiveKind::donut:
      value.radius = 120.0;
      value.inner_radius = 60.0;
      break;
    case PrimitiveKind::line:
      value.width = 240.0;
      break;
    case PrimitiveKind::arrow:
      value.width = 240.0;
      value.height = 140.0;
      value.thickness = 44.0;
      value.head_length = 72.0;
      break;
    case PrimitiveKind::capsule:
      value.width = 240.0;
      value.height = 100.0;
      value.corner_radius = 50.0;
      break;
    case PrimitiveKind::cross:
      value.width = value.height = 200.0;
      value.thickness = 64.0;
      break;
    case PrimitiveKind::spiral:
      value.radius = 120.0;
      value.inner_radius = 8.0;
      value.sweep_angle = 1080.0;
      break;
    case PrimitiveKind::gear:
      value.point_count = 12;
      value.radius = 120.0;
      value.inner_radius = 92.0;
      value.hole_radius = 30.0;
      break;
    case PrimitiveKind::trapezoid:
      value.width = 240.0;
      value.height = 140.0;
      value.top_width = 140.0;
      break;
    case PrimitiveKind::parallelogram:
      value.width = 240.0;
      value.height = 140.0;
      value.skew = 60.0;
      break;
    case PrimitiveKind::speech_bubble:
      value.width = 240.0;
      value.height = 150.0;
      value.corner_radius = 24.0;
      value.skew = -35.0;
      value.start_angle = -80.0;
      value.top_width = 60.0;
      value.head_length = 55.0;
      break;
    case PrimitiveKind::heart:
      value.width = 220.0;
      value.height = 190.0;
      value.inner_radius = 55.0;
      value.corner_radius = 12.0;
      break;
    case PrimitiveKind::cloud:
      value.width = 260.0;
      value.height = 160.0;
      value.point_count = 8;
      value.inner_radius = 0.18;
      value.corner_radius = 28.0;
      value.seed = 1;
      break;
    case PrimitiveKind::crescent:
      value.radius = 120.0;
      value.inner_radius = 95.0;
      value.skew = 45.0;
      break;
    case PrimitiveKind::teardrop:
      value.width = 160.0;
      value.height = 240.0;
      value.skew = 0.0;
      value.corner_radius = 18.0;
      break;
    case PrimitiveKind::tetromino:
      value.size = 80.0;
      value.tetromino_shape = TetrominoShape::t;
      value.corner_radius = 0.0;
      break;
    case PrimitiveKind::rose:
      value.radius = 120.0;
      value.start_angle = 0.0;
      value.rose_numerator = 5;
      value.rose_denominator = 1;
      break;
    case PrimitiveKind::maurer_rose:
      value.radius = 120.0;
      value.start_angle = 0.0;
      value.maurer_rose_n = 7;
      value.maurer_rose_d = 29;
      break;
    case PrimitiveKind::lissajous:
      value.width = value.height = 240.0;
      value.lissajous_frequency_x = 3;
      value.lissajous_frequency_y = 2;
      value.lissajous_phase = 90.0;
      break;
    case PrimitiveKind::hypocycloid:
      value.radius = 120.0;
      value.hypocycloid_cusps = 7;
      value.hypocycloid_levels = 5;
      value.hypocycloid_phase = 0.0;
      break;
    case PrimitiveKind::fractal_curve:
      value.width = value.height = 240.0;
      value.fractal_algorithm = FractalCurveAlgorithm::hilbert;
      value.fractal_order = 3;
      value.corner_radius = 0.0;
      break;
    case PrimitiveKind::pattern_grid:
      value.width = value.height = 400.0;
      value.pattern_grid = {};
      break;
    case PrimitiveKind::qr_code:
      value.qr_code = {};
      break;
    case PrimitiveKind::barcode:
      value.barcode.assign(BarcodeIntent{});
      break;
    case PrimitiveKind::grid:
      value.width = value.height = 160.0;
      value.grid_x_segments = value.grid_y_segments = 4;
      value.grid_spacing_mode = GridSpacingMode::per_step;
      value.grid_spacing_linked = true;
      value.grid_vertical_lines = value.grid_horizontal_lines = true;
      value.grid_random_offset = {};
      value.grid_random_scale = value.grid_random_scale_bias = 0.0;
      value.grid_random_rotation = 0.0;
      value.seed = 1;
      break;
    // Sized by its owning artboard at evaluation (artboard_sized_primitive).
    case PrimitiveKind::background:
    case PrimitiveKind::material:
      break;
    case PrimitiveKind::parametric_3d:
      value.parametric_3d = {};
      value.transform.spatial.enabled = true;
      break;
  }
}

}  // namespace

std::string_view primitive_kind_name(PrimitiveKind value) noexcept {
  for (const auto& type : kPrimitiveTypes) if (type.kind == value) return type.label;
  return "Circle";
}

std::optional<PrimitiveKind> parse_primitive_kind(std::string_view value) noexcept {
  for (const auto& type : kPrimitiveTypes)
    if (type.id == value || type.label == value) return type.kind;
  if (value == "qr_code" || value == "QR Code") return PrimitiveKind::qr_code;
  if (value == "pattern_grid" || value == "Pattern Grid") return PrimitiveKind::pattern_grid;
  if (value == "circle" || value == "Circle" || value == "ellipse" || value == "Ellipse")
    return PrimitiveKind::circle;
  if (value == "arc" || value == "Arc") return PrimitiveKind::arc;
  if (value == "pie" || value == "Pie" || value == "sector" || value == "Sector")
    return PrimitiveKind::pie;
  if (value == "star" || value == "Star") return PrimitiveKind::star;
  if (value == "polygon" || value == "Polygon") return PrimitiveKind::polygon;
  if (value == "donut" || value == "Donut") return PrimitiveKind::donut;
  if (value == "line" || value == "Line") return PrimitiveKind::line;
  if (value == "arrow" || value == "Arrow") return PrimitiveKind::arrow;
  if (value == "capsule" || value == "Capsule" || value == "pill" || value == "Pill")
    return PrimitiveKind::capsule;
  if (value == "cross" || value == "Cross" || value == "plus" || value == "Plus")
    return PrimitiveKind::cross;
  if (value == "spiral" || value == "Spiral") return PrimitiveKind::spiral;
  if (value == "gear" || value == "Gear" || value == "cog" || value == "Cog")
    return PrimitiveKind::gear;
  if (value == "trapezoid" || value == "Trapezoid") return PrimitiveKind::trapezoid;
  if (value == "parallelogram" || value == "Parallelogram")
    return PrimitiveKind::parallelogram;
  if (value == "speech_bubble" || value == "Speech Bubble" || value == "bubble" ||
      value == "Bubble" || value == "callout" || value == "Callout")
    return PrimitiveKind::speech_bubble;
  if (value == "heart" || value == "Heart" || value == "love" || value == "Love")
    return PrimitiveKind::heart;
  if (value == "cloud" || value == "Cloud") return PrimitiveKind::cloud;
  if (value == "crescent" || value == "Crescent" || value == "moon" || value == "Moon")
    return PrimitiveKind::crescent;
  if (value == "teardrop" || value == "Teardrop" || value == "drop" || value == "Drop")
    return PrimitiveKind::teardrop;
  if (value == "tetromino" || value == "Tetromino") return PrimitiveKind::tetromino;
  if (value == "rose" || value == "Rose" || value == "rose curve" ||
      value == "Rose Curve" || value == "rhodonea" || value == "Rhodonea")
    return PrimitiveKind::rose;
  if (value == "maurer_rose" || value == "maurer rose" || value == "Maurer Rose")
    return PrimitiveKind::maurer_rose;
  if (value == "lissajous" || value == "Lissajous" || value == "lissajous curve" ||
      value == "Lissajous Curve") return PrimitiveKind::lissajous;
  if (value == "hypocycloid" || value == "Hypocycloid") return PrimitiveKind::hypocycloid;
  if (value == "fractal curve" || value == "Fractal Curve") return PrimitiveKind::fractal_curve;
  if (value == "grid" || value == "Grid" || value == "line grid" ||
      value == "Line Grid") return PrimitiveKind::grid;
  return std::nullopt;
}

std::string_view grid_spacing_mode_name(GridSpacingMode value) noexcept {
  return value == GridSpacingMode::per_step ? "per-step" : "end-point";
}

std::optional<GridSpacingMode> parse_grid_spacing_mode(
    std::string_view value) noexcept {
  if (value == "per-step") return GridSpacingMode::per_step;
  if (value == "end-point") return GridSpacingMode::end_point;
  return std::nullopt;
}

Point primitive_grid_spacing(const PrimitiveIntent& value) noexcept {
  // A disabled family retains its frame span as one editable spacing interval.
  return {value.width / std::max(1U, value.grid_x_segments),
          value.height / std::max(1U, value.grid_y_segments)};
}

void set_primitive_grid_spacing(PrimitiveIntent& value, bool x_axis,
                                double spacing) noexcept {
  const bool linked = value.grid_spacing_linked && value.grid_x_segments != 0 &&
      value.grid_y_segments != 0;
  if (x_axis || linked)
    value.width = spacing * std::max(1U, value.grid_x_segments);
  if (!x_axis || linked)
    value.height = spacing * std::max(1U, value.grid_y_segments);
}

void set_primitive_grid_segments(PrimitiveIntent& value, bool x_axis,
                                 std::uint32_t segments) noexcept {
  auto& count = x_axis ? value.grid_x_segments : value.grid_y_segments;
  const auto previous = count;
  const auto spacing = primitive_grid_spacing(value);
  count = segments;
  // Disabling or restoring a family preserves the frame, including the other
  // family's line lengths. Only positive-to-positive Per Step edits resize it.
  if (previous != 0 && segments != 0 &&
      value.grid_spacing_mode == GridSpacingMode::per_step)
    set_primitive_grid_spacing(value, x_axis, x_axis ? spacing.x : spacing.y);
}

std::string_view stroke_cap_name(StrokeCap value) noexcept {
  switch (value) {
    case StrokeCap::butt: return "butt";
    case StrokeCap::round: return "round";
    case StrokeCap::square: return "square";
  }
  return "round";
}

std::optional<StrokeCap> parse_stroke_cap(std::string_view value) noexcept {
  if (value == "butt") return StrokeCap::butt;
  if (value == "round") return StrokeCap::round;
  if (value == "square") return StrokeCap::square;
  return std::nullopt;
}

bool valid_primitive_intent(const PrimitiveIntent& value) noexcept {
  if (value.kind == PrimitiveKind::parametric_3d && !valid_parametric_3d(value.parametric_3d)) return false;
  return finite_transform(value.transform) && is_finite(value.width) &&
      is_finite(value.size) && value.size >= 0.0 && value.size <= 1000000.0 &&
      value.tetromino_shape <= TetrominoShape::l &&
      value.rose_numerator >= 1 && value.rose_numerator <= 64 &&
      value.rose_denominator >= 1 && value.rose_denominator <= 64 &&
      value.maurer_rose_n >= 1 && value.maurer_rose_n <= 360 &&
      value.maurer_rose_d >= 1 && value.maurer_rose_d <= 360 &&
      value.lissajous_frequency_x >= 1 && value.lissajous_frequency_x <= 64 &&
      value.lissajous_frequency_y >= 1 && value.lissajous_frequency_y <= 64 &&
      is_finite(value.lissajous_phase) &&
      value.hypocycloid_cusps >= 3 && value.hypocycloid_cusps <= 64 &&
      value.hypocycloid_levels >= 1 && value.hypocycloid_levels <= 62 &&
      is_finite(value.hypocycloid_phase) &&
      valid_fractal_curve_algorithm(value.fractal_algorithm) &&
      value.fractal_order >= 1 && value.fractal_order <= kFractalCurveMaxOrder &&
      (value.kind != PrimitiveKind::hypocycloid ||
       (value.radius >= 0.0 && value.radius <= 1000000.0)) &&
      valid_pattern_grid(value.pattern_grid) &&
      valid_qr_code_intent(value.qr_code) &&
      valid_material_output_size(value.material_output_size) &&
      valid_material_preview_size(value.material_preview_size) &&
      valid_material_displacement(value.material_displacement_scale, value.material_displacement_midlevel) &&
      (value.kind != PrimitiveKind::barcode || valid_barcode_intent(value.barcode.read())) &&
      ((value.kind != PrimitiveKind::lissajous && value.kind != PrimitiveKind::fractal_curve &&
        value.kind != PrimitiveKind::pattern_grid) ||
       (value.width >= 0.0 && value.width <= 1000000.0 &&
        value.height >= 0.0 && value.height <= 1000000.0)) &&
      ((value.kind != PrimitiveKind::rose && value.kind != PrimitiveKind::maurer_rose) ||
       (value.radius >= 0.0 && value.radius <= 1000000.0)) &&
      is_finite(value.height) && is_finite(value.radius) &&
      is_finite(value.inner_radius) && is_finite(value.start_angle) &&
      is_finite(value.sweep_angle) && is_finite(value.corner_radius) &&
      is_finite(value.inner_corner_radius) && value.corner_radius >= 0.0 &&
      value.inner_corner_radius >= 0.0 && is_finite(value.thickness) &&
      is_finite(value.head_length) && value.thickness >= 0.0 &&
      value.head_length >= 0.0 && is_finite(value.hole_radius) &&
      is_finite(value.top_width) && is_finite(value.skew) &&
      value.hole_radius >= 0.0 && value.top_width >= 0.0 &&
      value.point_count <= 1024 && value.grid_x_segments <= 256 &&
      value.grid_y_segments <= 256 &&
      (value.grid_vertical_lines || value.grid_horizontal_lines) &&
      is_finite(value.grid_random_offset.x) &&
      is_finite(value.grid_random_offset.y) &&
      value.grid_random_offset.x >= 0.0 &&
      value.grid_random_offset.y >= 0.0 &&
      value.grid_random_offset.x <= 1000000.0 &&
      value.grid_random_offset.y <= 1000000.0 &&
      is_finite(value.grid_random_scale) && value.grid_random_scale >= 0.0 &&
      value.grid_random_scale <= 1.0 &&
      is_finite(value.grid_random_scale_bias) &&
      value.grid_random_scale_bias >= -1.0 &&
      value.grid_random_scale_bias <= 1.0 &&
      is_finite(value.grid_random_rotation) &&
      value.grid_random_rotation >= 0.0 &&
      value.grid_random_rotation <= 360.0;
}

const std::vector<PrimitiveIntent>& Document::primitives() const noexcept {
  return primitives_;
}

const PrimitiveIntent* Document::find_primitive(const Uuid& id) const noexcept {
  return indexed(primitives_, id);
}

Uuid Document::create_primitive(PrimitiveKind kind, const HierarchyTarget& target,
                                TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  if (!finite_transform(transform) || !board ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  PrimitiveIntent value;
  value.id = make_uuid_v7();
  value.kind = kind;
  value.transform = transform;
  apply_defaults(value);
  append(primitives_, value);
  if (!attach(value.id, target)) {
    pop_back(primitives_);
    return {};
  }
  // Open primitives are drawn by their stroke. A QR Code starts black, as does a
  // Background: the usual base for vignettes and full-frame looks. A Material's own fill shows
  // only while its graph is off: the default Base Color's 50 % grey.
  if (open_primitive(kind)) appearance.add_default_appearance(value.id, StrokeIntent{make_uuid_v7()});
  else appearance.add_default_appearance(value.id, FillIntent{make_uuid_v7(),
      kind == PrimitiveKind::qr_code || kind == PrimitiveKind::barcode ||
              kind == PrimitiveKind::background ? Color{0, 0, 0, 255}
      : kind == PrimitiveKind::material         ? Color{128, 128, 128, 255}
                                                : FillIntent{}.color});
  if (kind == PrimitiveKind::maurer_rose) {
    auto& entries = appearance.mutable_appearance_of(value.id)->base_entries;
    entries.front().enabled = false;
    AppearanceEntry stroke;
    stroke.id = make_uuid_v7();
    stroke.kind = AppearanceEntryKind::stroke;
    stroke.color = entries.front().color;
    stroke.stroke_width = 1.0;
    entries.push_back(std::move(stroke));
  }
  if (kind == PrimitiveKind::hypocycloid) {
    auto& entries = appearance.mutable_appearance_of(value.id)->base_entries;
    entries.front().enabled = false;
    AppearanceEntry stroke;
    stroke.id = make_uuid_v7();
    stroke.kind = AppearanceEntryKind::stroke;
    stroke.color = {240, 55, 75, 255};
    stroke.path_length_material.emplace();
    stroke.path_length_material->mode = PathGradientMode::index;
    stroke.path_length_material->stops = {
        {make_uuid_v7(), 0.0, stroke.color},
        {make_uuid_v7(), 0.25, {195, 65, 230, 255}},
        {make_uuid_v7(), 0.5, {70, 100, 245, 255}},
        {make_uuid_v7(), 0.75, {25, 185, 215, 255}},
        {make_uuid_v7(), 1.0, {45, 200, 105, 255}}};
    entries.push_back(std::move(stroke));
  }
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_primitive(const Uuid& id, PrimitiveIntent replacement) noexcept {
  auto* found = mutable_find<PrimitiveIntent>(id);
  if (replacement.id != id || !detail::valid_primitive_replacement(replacement, found)) return false;
  *found = std::move(replacement);
  mark_changed({id}, false);
  return true;
}

bool Document::replace_primitives(std::vector<PrimitiveIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  std::vector<Uuid> changed;
  changed.reserve(replacements.size());
  for (const auto& replacement : replacements) {
    if (!detail::valid_primitive_replacement(replacement, find_primitive(replacement.id)))
      return false;
    changed.push_back(replacement.id);
  }
  for (auto& replacement : replacements) {
    const Uuid id = replacement.id;
    *mutable_find<PrimitiveIntent>(id) = std::move(replacement);
  }
  mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
