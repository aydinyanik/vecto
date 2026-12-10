#include "vecto/core/editor_core.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/knife.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/hypocycloid.hpp"
#include "vecto/core/pattern_grid.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spline_3d.hpp"
#include "../evaluation/primitive_field_sampling.hpp"
#include "../geometry/barcode_geometry.hpp"

#include <string>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}

ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

// The Field layers of a primitive at the displayed frame, as the canvas draws them.
struct ConversionFields final {
  const Document& sampled;
  double frame{};
};

// The primitive's outline. With `fields`, its Field layers drive the shape exactly as
// hierarchy evaluation does: Whole Object targets are written into the copy and Per
// Point targets pose each point of the path.
CanonicalPath primitive_outline(const Document& document, const PrimitiveIntent& primitive,
                                std::optional<Rect> assigned, const ConversionFields* fields) {
  auto fielded = primitive;
  PrimitiveFieldSampling sampling;
  if (fields && !fielded.field_assignments.empty()) {
    if (const auto world = fields->sampled.world_matrix(primitive.id)) {
      EvalContext eval;
      eval.sampled = &fields->sampled;
      eval.frame = fields->frame;
      sampling = sample_primitive_fields(eval, fields->sampled, fielded, *world);
    }
  }
  auto evaluated = artboard_sized_primitive(document, fielded);
  if (assigned) { evaluated.width = assigned->width; evaluated.height = assigned->height; }
  const auto* points = sampling.points.get();
  if (evaluated.kind == PrimitiveKind::pattern_grid)
    return make_pattern_grid_path(evaluated, nullptr, points);
  if (evaluated.kind == PrimitiveKind::hypocycloid)
    return make_hypocycloid_path(evaluated, points);
  return make_primitive_path(evaluated, points);
}

std::optional<PathIntent> converted_path(const Document& document, const Uuid& id,
                                         std::optional<Rect> assigned,
                                         const ConversionFields* fields = nullptr) {
  PathIntent path;
  if (const auto* primitive = document.find_primitive(id)) {
    if (primitive->kind == PrimitiveKind::parametric_3d) return std::nullopt;
    path = editable_path_from_canonical(
        primitive_outline(document, *primitive, assigned, fields), primitive->id,
        primitive->name + " Curve", primitive->transform, primitive->parent,
        primitive->children);
    path.visibility = primitive->visibility;
    path.locks = primitive->locks;
    path.enabled = primitive->enabled;
    return path;
  }
  return std::nullopt;
}

// A plain shape that Convert to Curves turns into one curve in place. Text,
// knives, Image Trace and barcodes convert through Collapse into other objects.
bool convertible_shape(const Document& document, const Uuid& id) {
  const auto* primitive = document.find_primitive(id);
  return primitive && primitive->kind != PrimitiveKind::parametric_3d &&
      primitive->kind != PrimitiveKind::barcode && primitive->kind != PrimitiveKind::material &&
      primitive->kind != PrimitiveKind::background;
}

// Whether Convert to 3D Spline takes this object: a curve or plain shape that is a card.
bool spline_3d_source(const Document& document, const Uuid& id) {
  return (document.find_path(id) || convertible_shape(document, id)) && spatial_inherited(document, id);
}

bool depth_track(const AnimationTrack& track, const Uuid& owner) {
  if (track.owner != owner || !track.property.starts_with(kPathPointAnimationPrefix)) return false;
  return std::ranges::any_of(kSpline3DPointAnimationFields, [&](std::string_view field) {
    return track.property.ends_with(field);
  });
}

// True when flattening loses something: a point or handle off the plane, or a Z track.
bool flatten_discards_depth(const Document& document, const Spline3DIntent& spline) {
  if (!spline_3d_flat(spline)) return true;
  return std::ranges::any_of(document.base_animation_tracks(), [&](const AnimationTrack& track) {
    return depth_track(track, spline.id);
  });
}

}  // namespace

bool PathCommands::selection_convertible_to_spline_3d() const {
  const auto& document = editor_.session_.document;
  return std::ranges::any_of(editor_.session_.selection.ordered, [&](const Uuid& id) {
    return spline_3d_source(document, id);
  });
}

bool PathCommands::selection_has_spline_3d() const {
  const auto& document = editor_.session_.document;
  return std::ranges::any_of(editor_.session_.selection.ordered, [&](const Uuid& id) {
    return document.splines_3d.find(id) != nullptr;
  });
}

bool PathCommands::selection_flatten_discards_depth() const {
  const auto& document = editor_.session_.document;
  return std::ranges::any_of(editor_.session_.selection.ordered, [&](const Uuid& id) {
    const auto* spline = document.splines_3d.find(id);
    return spline && flatten_discards_depth(document, *spline);
  });
}

ActionResult PathCommands::convert_selection_to_spline_3d() {
  if (editor_.session_.transaction)
    return failure("finish the active edit before converting to a 3D Spline");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto& displayed = editor_.session.evaluated_document();
  const ConversionFields fields{displayed, static_cast<double>(editor_.timeline_.current_frame)};
  std::size_t converted{};
  for (const auto& id : editor_.session_.selection.ordered) {
    if (!spline_3d_source(candidate, id)) continue;
    if (candidate.effective_lock(id, LockScope::transform))
      return failure("Convert to 3D Spline: " + candidate.object_of(id)->name + " is locked");
    // A plain shape becomes a curve first, as Convert to Curves makes it.
    if (auto path = converted_path(candidate, id, layout_assigned_frame(displayed, id), &fields))
      if (!candidate.replace_with_path(id, std::move(*path)))
        return failure("Convert to 3D Spline: conversion to curves failed");
    const auto* path = candidate.find_path(id);
    if (!path) continue;
    const std::string name = path->name;
    if (!path->children.empty())
      return failure("Convert to 3D Spline: " + name + " has child objects. A 3D Spline cannot hold children.");
    if (path->parent && !candidate.find_group(*path->parent))
      return failure("Convert to 3D Spline: " + name + " is inside " +
                     candidate.object_of(*path->parent)->name + ", which only accepts 2D paths.");
    // A point binding stores a 2D position, so bound points are baked where they are shown.
    if (has_path_point_bindings(*path)) {
      PathIntent baked = *path;
      for (auto& contour : baked.contours) {
        for (auto& anchor : contour.anchors) {
          if (!anchor.binding) continue;
          transform_path_anchor(anchor, path_point_binding_matrix(displayed, id, *anchor.binding));
          anchor.binding.reset();
        }
      }
      if (!candidate.replace_path(id, std::move(baked)))
        return failure("Convert to 3D Spline: the bound points of " + name + " could not be baked");
    }
    if (!candidate.splines_3d.convert_path(id))
      return failure("Convert to 3D Spline: " + name + " could not be converted");
    ++converted;
  }
  if (converted == 0)
    return failure("Convert to 3D Spline: select a curve or shape that has 3D on");
  // Something that only reads 2D paths, such as Text on a Path or a Spline deformer, still refers
  // to it. A Path Field reads a 3D Spline (is_path_field_source), so it does not refuse.
  if (!candidate.finite())
    return failure("Convert to 3D Spline: the selection is used by an object that only accepts 2D paths");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Convert to 3D Spline", before);
  return success(std::to_string(converted) + " object(s) converted to 3D Splines");
}

ActionResult PathCommands::flatten_selection_to_paths(bool discard_depth) {
  if (editor_.session_.transaction)
    return failure("finish the active edit before flattening");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::size_t flattened{};
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* spline = candidate.splines_3d.find(id);
    if (!spline) continue;
    const std::string name = spline->name;
    if (candidate.effective_lock(id, LockScope::transform))
      return failure("Flatten to Path: " + name + " is locked");
    if (!discard_depth && flatten_discards_depth(candidate, *spline))
      return failure("Flatten to Path: " + name +
                     " has points off its plane or Z keys. Flattening drops them; confirm to continue.");
    if (!candidate.splines_3d.flatten(id))
      return failure("Flatten to Path: " + name + " could not be flattened");
    ++flattened;
  }
  if (flattened == 0)
    return failure("Flatten to Path: select a 3D Spline");
  if (!candidate.finite())
    return failure("Flatten to Path: the flattened document is invalid");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Flatten to Path", before);
  return success(std::to_string(flattened) + " 3D Spline(s) flattened to Paths");
}

ActionResult PathCommands::convert_selection_to_curves() {
  bool barcode = false;
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* primitive = editor_.session_.document.find_primitive(id);
    if (primitive && primitive->kind == PrimitiveKind::parametric_3d)
      return failure("Parametric 3D shapes cannot be converted to planar curves");
    if (!primitive || primitive->kind != PrimitiveKind::barcode) continue;
    // A barcode that cannot be encoded would silently become an empty path.
    if (const auto bounds = barcode_bounds(primitive->barcode.read()); !(bounds.width > 0 && bounds.height > 0)) {
      const auto detail = barcode_diagnostic(primitive->barcode.read());
      return failure("Convert to Curves: " + primitive->name + " cannot be encoded" +
                     (detail.empty() ? std::string() : ": " + detail));
    }
    barcode = true;
  }
  // Barcodes convert through the evaluated result, which keeps the background
  // card and intrinsic module colours as separately filled curves.
  if (barcode || std::ranges::any_of(editor_.session_.selection.ordered, [&](const auto& id) {
        const auto* generator = editor_.session_.document.find_generate_modifier(id);
        return is_knife(editor_.session_.document, id) || editor_.session_.document.find_text(id) ||
            (generator && generator->kind == GenerateModifierKind::image_trace);
      }))
    return editor_.hierarchy.collapse_selection();
  if (editor_.session_.transaction)
    return failure("finish the active edit before converting to curves");
  if (editor_.session_.selection.ordered.empty())
    return failure("select one or more primitives to convert");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::size_t converted{};
  const auto& displayed = editor_.session.evaluated_document();
  const ConversionFields fields{displayed, static_cast<double>(editor_.timeline_.current_frame)};
  for (const auto& id : editor_.session_.selection.ordered) {
    auto path = converted_path(candidate, id, layout_assigned_frame(displayed, id), &fields);
    if (!path) continue;
    if (!candidate.replace_with_path(id, std::move(*path)))
      return failure("conversion to curves failed atomically");
    ++converted;
  }
  if (converted == 0)
    return failure("selection contains no convertible primitives");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Convert to Curves", before);
  return success(std::to_string(converted) +
                 " object(s) converted to editable curves");
}

ActionResult PathCommands::convert_selection_glyphs_to_curves() {
  if (std::ranges::none_of(editor_.session_.selection.ordered, [&](const auto& id) {
        return editor_.session_.document.find_text(id) != nullptr;
      }))
    return failure("select one or more text objects to convert glyphs");
  return editor_.hierarchy.collapse_selection(TextCurveSplit::glyphs);
}

ActionResult PathCommands::convert_primary_primitive_for_corner_edit(
    const std::vector<PathAnchorOrdinal>& selected_anchors) {
  if (!editor_.session_.transaction)
    return failure("corner conversion requires an active transaction");
  if (editor_.session_.selection.ordered.size() != 1 || !editor_.session_.selection.primary)
    return failure("select one primitive for corner editing");
  const Uuid owner = *editor_.session_.selection.primary;
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("primitive is locked");
  auto path = converted_path(editor_.session_.document, owner, layout_assigned_frame(editor_.session.evaluated_document(), owner));
  if (!path) return failure("selection is not a convertible primitive");
  std::vector<PathComponentRef> components;
  components.reserve(selected_anchors.size());
  for (const auto ordinal : selected_anchors) {
    if (ordinal.contour >= path->contours.size() ||
        ordinal.anchor >= path->contours[ordinal.contour].anchors.size())
      return failure("primitive corner selection is unavailable");
    const auto& contour = path->contours[ordinal.contour];
    components.push_back({owner, contour.id, contour.anchors[ordinal.anchor].id,
                          PathComponent::anchor});
  }
  if (components.empty())
    return failure("select one or more primitive corners");
  if (!editor_.session_.document.replace_with_path(owner, std::move(*path)))
    return failure("primitive corner conversion failed");
  editor_.session_.path_components = std::move(components);
  editor_.session_.primary_path_component = editor_.session_.path_components.back();
  editor_.evaluate();
  return success();
}

}  // namespace vecto::core
