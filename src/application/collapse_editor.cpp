#include "vecto/core/editor_core.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/collapse.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../evaluation/deformer_text_clip.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
// Per-curve naming and pivot for expanded text; empty for other output.
struct ExpandedText final {
  std::string name;
  // Item-local baseline pivot of a glyph curve.
  std::optional<Point> pivot;
};

std::size_t contour_count(const CanonicalPath& path) {
  return static_cast<std::size_t>(std::ranges::count(path.elements, PathVerb::move, &PathElement::verb));
}

// Splits each paint batch at glyph boundaries. Glyph outlines share the batch
// path's contour order; deformers may subdivide contours but never reorder them.
std::optional<TextPaintPlan> glyph_plan(const TextPaintPlan& plan, const EvaluatedTextLayout& layout) {
  TextPaintPlan result;
  for (const auto& batch : plan.batches) {
    if (!batch.path || batch.glyph_end > layout.glyphs.size()) return std::nullopt;
    std::size_t total{};
    for (auto glyph = batch.glyph_start; glyph < batch.glyph_end; ++glyph)
      if (layout.glyphs[glyph].outline) total += contour_count(*layout.glyphs[glyph].outline);
    if (total != contour_count(*batch.path)) return std::nullopt;
    auto element = batch.path->elements.begin();
    for (auto glyph = batch.glyph_start; glyph < batch.glyph_end; ++glyph) {
      const auto& source = layout.glyphs[glyph];
      const auto contours = source.outline ? contour_count(*source.outline) : 0;
      if (contours == 0) continue;
      auto path = std::make_shared<CanonicalPath>();
      path->fill_rule = batch.path->fill_rule;
      bool first = true;
      for (std::size_t moves{}; element != batch.path->elements.end(); ++element) {
        if (element->verb == PathVerb::move && moves++ == contours) break;
        const std::size_t count = element->verb == PathVerb::cubic ? 3 : element->verb == PathVerb::quadratic ? 2 :
            element->verb == PathVerb::close ? 0 : 1;
        for (std::size_t index = 0; index < count; ++index) {
          const auto point = element->points[index];
          path->bounds = first ? Rect{point.x, point.y, 0, 0} : united(path->bounds, Rect{point.x, point.y, 0, 0});
          first = false;
        }
        path->elements.push_back(*element);
      }
      auto piece = batch;
      piece.kind = TextBatchKind::isolated_glyph;
      piece.glyph_start = glyph; piece.glyph_end = glyph + 1;
      piece.byte_start = source.byte_start; piece.byte_end = source.byte_end;
      piece.path = std::move(path);
      result.batches.push_back(std::move(piece));
    }
  }
  return result;
}

// Text becomes one curve per paint batch (or glyph), matching the renderer: the
// batch color replaces the base solid Fill and a rich-text span Stroke follows the
// stack. The area-text frame clips glyph outlines before they become curves.
ActionResult expand_text_items(std::vector<DrawItem>& items, TextCurveSplit split,
                               const Document& sampled, std::vector<ExpandedText>& details) {
  std::vector<DrawItem> expanded;
  expanded.reserve(items.size());
  details.clear();
  for (auto& item : items) {
    if (!item.text_paint_plan || item.text_paint_plan->batches.empty()) {
      expanded.push_back(std::move(item));
      details.emplace_back();
      continue;
    }
    const auto layout = item.text_layout;
    if (split == TextCurveSplit::glyphs) {
      const auto glyphs = layout ? glyph_plan(*item.text_paint_plan, *layout) : std::nullopt;
      if (!glyphs)
        return {false, "Convert Glyphs to Curves: deformed or clipped text cannot be separated into glyphs; use Convert to Curves"};
      item.text_paint_plan = std::make_shared<TextPaintPlan>(*glyphs);
    }
    if (const auto error = prepare_deformer_text_clip(item, "Convert to Curves"))
      return {false, "Collapse: " + *error};
    const auto plan = std::move(item.text_paint_plan);
    item.text_layout.reset();
    if (!item.appearance_resolved && item.appearance_layers.empty()) {
      EvaluatedAppearanceEntry fill;
      fill.color = item.color;
      item.appearance_program = {std::move(fill)};
      item.appearance_resolved = true;
    }
    const auto* text = sampled.find_text(item.owner);
    if (!text) text = sampled.find_text(item.source);
    for (const auto& batch : plan->batches) {
      if (!batch.path || batch.path->elements.empty()) continue;
      auto piece = item;
      piece.path = batch.path;
      for (auto& entry : piece.appearance_program)
        if (entry.kind == AppearanceEntryKind::fill && !entry.tag &&
            entry.material.type == FillMaterialType::solid) entry.color = batch.color;
      if (batch.stroke && batch.stroke->width > 0) {
        EvaluatedAppearanceEntry stroke;
        stroke.kind = AppearanceEntryKind::stroke;
        stroke.color = batch.stroke->color;
        stroke.stroke_width = batch.stroke->width;
        stroke.stroke_cap = StrokeCap::round;
        stroke.stroke_join = StrokeJoin::round;
        piece.appearance_program.push_back(std::move(stroke));
      }
      ExpandedText detail;
      if (split == TextCurveSplit::glyphs) {
        // Baseline pivot, as Text Effector members use: mid-advance on the baseline.
        const auto& glyph = layout->glyphs[batch.glyph_start];
        detail.pivot = Point{glyph.position.x + glyph.tangent.x * glyph.advance * .5,
                             glyph.position.y + glyph.tangent.y * glyph.advance * .5};
        if (text && batch.byte_end <= text->content.size() && batch.byte_start < batch.byte_end)
          detail.name = text->content.substr(batch.byte_start, batch.byte_end - batch.byte_start);
      }
      expanded.push_back(std::move(piece));
      details.push_back(std::move(detail));
    }
  }
  items = std::move(expanded);
  return {true, {}};
}
} // namespace

bool HierarchyCommands::selection_can_collapse() const {
  return editor_.session_.document_open && !editor_.session_.transaction && !editor_.session_.text_edit &&
      editor_.session_.document.hierarchy.collapse_eligibility(editor_.session_.selection.ordered).ok;
}

ActionResult HierarchyCommands::collapse_selection(TextCurveSplit split) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "Collapse: open a document and finish the active edit first"};
  if (const auto eligible = editor_.session_.document.hierarchy.collapse_eligibility(editor_.session_.selection.ordered); !eligible.ok) return eligible;
  const auto roots = editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
  // A Live Fill without children draws its region from its parent's output, so its own branch
  // holds no curves: converting it bakes that region, as Expand does.
  const auto childless_live_fill = [&](const Uuid& id) {
    const auto* group = editor_.session_.document.find_group(id);
    const auto* children = editor_.session_.document.children_of(id);
    return group && group->live_paint && (!children || children->empty());
  };
  if (std::ranges::all_of(roots, childless_live_fill)) return PaintLayerCommands{editor_}.expand_live_paint(roots);
  if (std::ranges::any_of(roots, childless_live_fill))
    return {false, "Collapse: convert a Live Fill without children on its own"};
  const auto collapse_frame = editor_.timeline_.current_frame;
  Document candidate = editor_.session_.document;
  if (const auto collapsed = collapse_into(candidate, roots, split); !collapsed.ok) return collapsed;
  editor_.motion.end_motion_audition();
  editor_.timeline_.current_frame = collapse_frame;
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = roots;
  editor_.repair_selection();
  std::erase_if(editor_.timeline_.timeline_selection.tracks, [&](const auto& id) { return !editor_.session_.document.find_container_animation_track(id); });
  std::erase_if(editor_.timeline_.timeline_selection.keys, [&](const auto& key) { return !editor_.session_.document.find_container_animation_track(key.track); });
  if (editor_.timeline_.timeline_selection.primary_key && !editor_.session_.document.find_container_animation_track(editor_.timeline_.timeline_selection.primary_key->track))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history(split == TextCurveSplit::glyphs ? "Convert Glyphs to Curves" : "Collapse (Current Frame)", before);
  return {true, {}};
}

ActionResult HierarchyCommands::collapse_into(Document& candidate, const std::vector<Uuid>& roots,
                                              TextCurveSplit split) {
  if (const auto eligible = candidate.hierarchy.collapse_eligibility(roots); !eligible.ok) return eligible;
  const auto sampled = sampled_document_at_frame(candidate, editor_.timeline_.current_frame, candidate.mutation_revision(), {});
  std::vector<CollapsedBranch> replacements;
  std::size_t curve_count{}, element_count{};
  const bool traces_only = std::ranges::all_of(roots, [&](const auto& id) {
    const auto* generator = sampled->find_generate_modifier(id);
    return generator && generator->kind == GenerateModifierKind::image_trace;
  });
  const std::size_t curve_budget = traces_only ? 65536 : 4096;
  for (const auto& root : roots) {
    const auto world = sampled->world_matrix(root);
    const auto root_inverse = world ? inverse(*world) : std::nullopt;
    if (!root_inverse) return {false, "Collapse: sampled root world transform is singular"};
    std::vector<DrawItem> items;
    std::shared_ptr<const EvaluatedPointSource> points;
    const auto* point_generator = sampled->find_point_generator(root);
    if (const auto captured = editor_.evaluation_.evaluator().capture_collapse_branch(sampled, root, items,
            point_generator ? &points : nullptr); !captured.ok) return captured;
    std::vector<ExpandedText> text_details;
    if (const auto expanded = expand_text_items(items, split, *sampled, text_details); !expanded.ok) return expanded;
    CollapsedBranch branch;
    branch.root = root;
    branch.opacity = sampled->object_of(root)->opacity;
    branch.blend_mode = sampled->object_of(root)->blend_mode;
    branch.visibility = sampled->object_of(root)->visibility;
    if (point_generator) {
      if (!points || points->warning || points->points.size() > kMaximumPointCloudPoints)
        return {false, "Collapse: Point Generator has no valid editable point output within the 100000-point limit"};
      PointCloudIntent cloud;
      cloud.display_color = point_generator->display_color;
      cloud.display_size = point_generator->display_size;
      cloud.show_orientation = point_generator->show_orientation;
      cloud.points = points->points;
      for (auto& point : cloud.points) point.id = make_uuid_v7();
      branch.point_cloud = std::move(cloud);
    }
    std::vector<std::pair<std::pair<Uuid, std::uint32_t>, std::size_t>> knife_pieces;
    for (const auto& item : items) {
      const auto& text_detail = text_details[static_cast<std::size_t>(&item - items.data())];
      if (!item.paint_visible || !item.path || item.path->elements.empty()) continue;
      if (++curve_count > curve_budget || (element_count += item.path->elements.size()) > 1000000)
        return {false, "Collapse: evaluated result exceeds the " + std::to_string(curve_budget) + "-curve / 1000000-element command budget"};
      if (item.stale || !item.image_key.empty() || item.filter_input || item.local_clip ||
          item.local_clip_path || item.continuous_blend_owner)
        return {false, "Collapse: clipped, layered, raster, temporal or continuous Blend output is unsupported"};
      for (const auto& scope : item.composite_scopes)
        if (scope.object != root && (scope.opacity != 1.0 ||
            (scope.blend_mode != BlendMode::normal && scope.blend_mode != BlendMode::pass_through)))
          return {false, "Collapse: nested opacity or blend scopes cannot be flattened safely"};
      for (const auto& style : item.style_program)
        if (std::ranges::any_of(style.effects, [](const auto& effect) { return effect.enabled; }))
          return {false, "Collapse: live raster or temporal effects cannot become editable curves"};
      std::vector<AppearanceEntry> appearance;
      auto program = item.appearance_program;
      if (!item.appearance_layers.empty()) {
        program.clear();
        for (const auto& layer : item.appearance_layers) {
          // A layer already covering exactly the result needs no clipping or
          // new geometry operation. General source-layer clipping is unsupported.
          if (!layer.path || *layer.path != *item.path || layer.replay_transform != AffineTransform{} ||
              layer.material_mesh || !layer.sdf_sources.empty() ||
              (layer.clip_to_result && layer.kind == AppearanceEntryKind::stroke))
            return {false, "Collapse: source appearance layers require unsupported clipping or material transport"};
          EvaluatedAppearanceEntry entry;
          entry.kind = layer.kind; entry.color = layer.color; entry.opacity = layer.opacity;
          entry.stroke_width = layer.stroke_width; entry.stroke_cap = layer.stroke_cap;
          entry.stroke_alignment = layer.stroke_alignment; entry.stroke_join = layer.stroke_join;
          entry.miter_limit = layer.miter_limit; entry.blend_mode = layer.blend_mode;
          entry.material = layer.material; entry.mapping_bounds = layer.mapping_bounds;
          entry.mapping_world = layer.mapping_world;
          program.push_back(std::move(entry));
        }
      }
      bool mapped_fill{};
      for (const auto& entry : program) {
        const bool knife_result = item.knife_piece_owner.has_value();
        const bool along_curve = knife_result && entry.path_length_material &&
            entry.path_length_material->mode == PathGradientMode::along_curve;
        const bool independent_material = knife_result &&
            (entry.material.type == FillMaterialType::index_gradient ||
             entry.material.type == FillMaterialType::sdf_gradient ||
             entry.material.type == FillMaterialType::curvature ||
             entry.material.type == FillMaterialType::thickness);
        const bool gradient = (entry.kind == AppearanceEntryKind::fill || knife_result) &&
            (entry.material.type == FillMaterialType::linear_gradient ||
              entry.material.type == FillMaterialType::radial_gradient ||
              entry.material.type == FillMaterialType::conic_gradient ||
              entry.material.type == FillMaterialType::diamond_gradient ||
              (knife_result && entry.material.type == FillMaterialType::noise));
        if ((!gradient && !independent_material && entry.material.type != FillMaterialType::solid) || entry.material_mesh || entry.blend_paint ||
            (!knife_result && (entry.path_length_material || !entry.sdf_sources.empty() ||
             !entry.source_pressure_profile.empty())) ||
            !entry.stroke_width_modulations.empty() || entry.brush_family != BrushFamily::none ||
            (!knife_result && item.independent_stroke_contours && entry.kind == AppearanceEntryKind::stroke) ||
            entry.blend_mode != BlendMode::normal)
          return {false, "Collapse: complex/mesh materials, pressure, gradient or independent-contour strokes and appearance blending are unsupported"};
        AppearanceEntry baked;
        baked.id = make_uuid_v7(); baked.kind = entry.kind; baked.color = entry.color;
        baked.opacity = entry.opacity; baked.stroke_width = entry.stroke_width;
        baked.stroke_alignment = entry.stroke_alignment; baked.stroke_cap = entry.stroke_cap;
        baked.stroke_join = entry.stroke_join; baked.miter_limit = entry.miter_limit;
        baked.dash_offset = entry.dash_offset;
        baked.stroke_width_profile = entry.stroke_width_profile;
        for (auto& knot : baked.stroke_width_profile) knot.id = make_uuid_v7();
        baked.stroke_pressure_influence = entry.stroke_pressure_influence;
        if (knife_result) {
          if (along_curve) {
            baked.path_length_material = entry.path_length_material;
            for (auto& stop : baked.path_length_material->stops) stop.id = make_uuid_v7();
          }
          if (independent_material) {
            mapped_fill = mapped_fill || entry.material.type == FillMaterialType::sdf_gradient ||
                entry.material.type == FillMaterialType::curvature || entry.material.type == FillMaterialType::thickness;
            baked.material = entry.material;
            for (auto& stop : baked.material.stops) stop.id = make_uuid_v7();
            if (entry.material.type == FillMaterialType::index_gradient) {
              baked.color = geometry::to_document_color(sample_index_gradient(entry.material.stops,
                  item.member_index, item.member_count, gradient_ramp_window(entry.material),
                  entry.material.index_spacing, entry.material.index_reverse, entry.material.extend,
                  entry.material.interpolation));
              baked.material = {};
            }
          }
        }
        for (const auto length : entry.dash_pattern) baked.dash_pattern.push_back({length});
        if (gradient) {
          AffineTransform source;
          if (entry.material.mapping_space == MappingSpace::world) {
            source = compose(AffineTransform{1, 0, 0, -1, 0, 0}, entry.mapping_world);
          } else {
            const auto old = entry.mapping_bounds;
            if (old.width == 0.0 || old.height == 0.0)
              return {false, "Collapse: gradient source has a degenerate mapping domain"};
            source = {1.0 / old.width, 0, 0, -1.0 / old.height,
                      -old.x / old.width, (old.y + old.height) / old.height};
          }
          // Retain the mapping from item-local coordinates until the editable
          // Path's actual mapping domain is known below.
          baked.material = entry.material;
          baked.material.mapping_space = MappingSpace::object_bounds;
          baked.material.mapping_transform = compose(entry.material.mapping_transform, source);
          baked.material.extend = entry.material.extend;
          baked.material.sampling = entry.material.sampling;
          baked.material.stops = entry.material.stops;
          for (auto& stop : baked.material.stops) stop.id = make_uuid_v7();
          mapped_fill = true;
        }
        appearance.push_back(std::move(baked));
      }
      if (!item.appearance_resolved && item.appearance_layers.empty()) {
        AppearanceEntry entry; entry.id = make_uuid_v7(); entry.color = item.color;
        if (item.role == DrawRole::stroke && item.stroke) {
          if (item.independent_stroke_contours)
            return {false, "Collapse: independent-contour stroke output is unsupported"};
          entry.kind = AppearanceEntryKind::stroke; entry.color = item.stroke->color;
          entry.stroke_width = item.stroke->width; entry.stroke_cap = item.stroke->cap;
        }
        appearance.push_back(std::move(entry));
      }
      if (appearance.empty()) continue;
      auto path = item.path;
      const auto relative = compose(*root_inverse, item.world_matrix);
      TransformIntent local;
      const bool strokes = std::ranges::any_of(appearance, [](const auto& entry) {
        return entry.kind == AppearanceEntryKind::stroke;
      });
      // Fill-only geometry can be expressed directly in root space. Keep stroke
      // space as an exact static affine child instead of changing stroke widths.
      if (!strokes && !mapped_fill) path = transform_canonical_path(path, relative);
      else if (relative != AffineTransform{})
        local.affine = std::array<double, 6>{relative.a, relative.b, relative.c, relative.d, relative.tx, relative.ty};
      if (!path) return {false, "Collapse: root-local curve conversion failed"};
      // The first base Stroke of the curve's stack pads its Fill mapping bounds.
      const auto stroke = std::ranges::find(appearance, AppearanceEntryKind::stroke, &AppearanceEntry::kind);
      auto editable = editable_path_from_canonical(*path, make_uuid_v7(),
          text_detail.name.empty() ? candidate.object_of(root)->name + " Curve" : text_detail.name, local, {}, {});
      const auto contours = geometry::build_arc_length_table(*path, EvaluationQuality::final).contours;
      for (auto& entry : appearance) {
        std::vector<StrokeWidthKnot> profile;
        for (const auto& knot : entry.stroke_width_profile) {
          if (knot.contour.empty()) { profile.push_back(knot); continue; }
          for (std::size_t i = 0; i < contours.size() && i < editable.contours.size(); ++i)
            if (contours[i].source_contour == knot.contour) {
              auto copy = knot; copy.id = make_uuid_v7(); copy.contour = editable.contours[i].id;
              profile.push_back(std::move(copy));
            }
        }
        entry.stroke_width_profile = std::move(profile);
      }
      if (item.knife_piece_owner)
        for (const auto& entry : program) if (!entry.source_pressure_profile.empty()) {
          editable.pressure_profile = entry.source_pressure_profile;
          break;
        }
      if (mapped_fill) {
        auto bounds = make_editable_path(editable).bounds;
        // make_path_item binds Fill mapping to tight editable-curve bounds,
        // expanded by the first base Stroke, not captured control-point bounds.
        if (stroke != appearance.end()) {
          const double half = stroke->stroke_width * 0.5;
          bounds = {bounds.x - half, bounds.y - half,
                    bounds.width + 2.0 * half, bounds.height + 2.0 * half};
        }
        if (bounds.width == 0.0 || bounds.height == 0.0)
          return {false, "Collapse: gradient result has a degenerate mapping domain"};
        const AffineTransform parameter_to_local{bounds.width, 0, 0, -bounds.height,
                                                bounds.x, bounds.y + bounds.height};
        for (auto& entry : appearance) {
          if (entry.material.type != FillMaterialType::solid &&
              entry.material.type != FillMaterialType::sdf_gradient &&
              entry.material.type != FillMaterialType::curvature &&
              entry.material.type != FillMaterialType::thickness)
            entry.material.mapping_transform = compose(entry.material.mapping_transform, parameter_to_local);
          if (entry.kind == AppearanceEntryKind::stroke && entry.material.type == FillMaterialType::linear_gradient) {
            PathLengthMaterialIntent ramp;
            ramp.mode = PathGradientMode::linear; ramp.stops = entry.material.stops;
            ramp.extend = entry.material.extend; ramp.interpolation = entry.material.interpolation;
            ramp.mapping_transform = entry.material.mapping_transform;
            entry.path_length_material = std::move(ramp); entry.material = {};
          }
        }
      }
      std::optional<std::size_t> parent_curve;
      if (item.knife_piece_owner) {
        const auto key = std::pair{*item.knife_piece_owner, item.knife_piece_index};
        if (item.knife_piece_boundary) {
          const auto found = std::ranges::find(knife_pieces, key, &decltype(knife_pieces)::value_type::first);
          if (found != knife_pieces.end()) {
            parent_curve = found->second;
            const auto parent_inverse = inverse(affine_from(branch.curves[*parent_curve].path.transform));
            if (!parent_inverse) return {false, "Collapse: Knife piece transform is singular"};
            const auto child = compose(*parent_inverse, affine_from(editable.transform));
            editable.transform = {};
            editable.transform.affine = std::array<double, 6>{child.a, child.b, child.c, child.d, child.tx, child.ty};
            editable.name = "Original Edge";
          }
        } else knife_pieces.push_back({key, branch.curves.size()});
      }
      // Glyph curves keep their axis on the text baseline. Gradient mappings stay
      // bound to the converted curve's own coordinates, so they keep the root axis.
      if (text_detail.pivot && !mapped_fill) {
        const auto pivot = !strokes ? transform_point(relative, *text_detail.pivot) : *text_detail.pivot;
        for (auto& contour : editable.contours)
          for (auto& anchor : contour.anchors) {
            anchor.position = {anchor.position.x - pivot.x, anchor.position.y - pivot.y};
            if (anchor.binding) anchor.binding->bind_position = {anchor.binding->bind_position.x - pivot.x,
                                                                anchor.binding->bind_position.y - pivot.y};
          }
        if (editable.transform.affine) {
          const auto moved = compose(affine_from(editable.transform), AffineTransform{1, 0, 0, 1, pivot.x, pivot.y});
          editable.transform.affine = std::array<double, 6>{moved.a, moved.b, moved.c, moved.d, moved.tx, moved.ty};
        } else {
          editable.transform.position = pivot;
        }
      }
      branch.curves.push_back({std::move(editable), std::move(appearance), parent_curve});
    }
    if (branch.curves.empty() && !branch.point_cloud) return {false, "Collapse: selected subtree has no painted editable curves"};
    replacements.push_back(std::move(branch));
  }
  return candidate.hierarchy.replace_collapsed_branches(std::move(replacements));
}
} // namespace vecto::core
