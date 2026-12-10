#include "vecto/core/editor_core.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/brush_properties.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
namespace {
#include "appearance_parameter_animation_edit.inc"
const AppearanceEntry* top_stroke(const std::vector<AppearanceEntry>* entries) {
  if (!entries) return nullptr;
  for (auto it = entries->rbegin(); it != entries->rend(); ++it)
    if (it->kind == AppearanceEntryKind::stroke && it->enabled) return &*it;
  for (auto it = entries->rbegin(); it != entries->rend(); ++it)
    if (it->kind == AppearanceEntryKind::stroke) return &*it;
  return nullptr;
}
}
ActionResult PencilCommands::set_drawing_brush(std::optional<AppearanceEntry> brush) {
  if (brush && (brush->kind != AppearanceEntryKind::stroke || !valid_appearance_entry(*brush)))
    return {false, "Invalid drawing brush"};
  if (editor_.tools_.drawing_brush == brush) return {true, {}};
  editor_.tools_.drawing_brush = std::move(brush);
  if (editor_.tools_.drawing_brush) prepare_paint_brush(*editor_.tools_.drawing_brush);
  if (editor_.tools_.pencil_stroke) editor_.tools_.pencil_stroke->brush_preview.reset();
  return {true, {}};
}
namespace {
bool same_brush_settings(AppearanceEntry left, const AppearanceEntry& right) {
  left.id = right.id;
  return left == right;
}
}  // namespace
void PencilCommands::keep_temporary_brush(AppearanceEntry brush) {
  auto& brushes = editor_.tools_.temporary_brushes;
  std::erase_if(brushes, [&](const auto& kept) { return same_brush_settings(kept, brush); });
  brushes.insert(brushes.begin(), std::move(brush));
}
bool PencilCommands::remove_temporary_brush(const AppearanceEntry& brush) {
  return std::erase_if(editor_.tools_.temporary_brushes,
                       [&](const auto& kept) { return same_brush_settings(kept, brush); }) != 0;
}
const std::vector<AppearanceEntry>& PencilCommands::temporary_brushes() const noexcept {
  return editor_.tools_.temporary_brushes;
}
ActionResult PencilCommands::restore_brush_settings(const Document& source, const Document& preview,
    const AppearanceEntrySelection& target) {
  if(!editor_.session_.document_open)return {false,"The brush document is closed"};
  const auto before=editor_.snapshot();Document candidate=editor_.session_.document;
  if(!candidate.appearance.restore_brush_settings(source,preview,target))return {false,"Unable to restore brush settings"};
  if(candidate==editor_.session_.document)return {true,{}};
  publish_component_edit(editor_.session_.document,std::move(candidate),{target.target.id});editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Cancel Brush Settings",before);
  return {true,{}};
}
std::shared_ptr<const DrawItem> PencilCommands::drawing_brush_preview() const {
  if (!editor_.tools_.drawing_brush || !editor_.tools_.drawing_brush->brush_enabled ||
      editor_.tools_.drawing_brush->brush_family == BrushFamily::none || !editor_.tools_.pencil_stroke || editor_.tools_.pencil_stroke->sculpt_target ||
      editor_.tools_.pencil_stroke->samples.size() < 2) return {};
  auto& cached = editor_.tools_.pencil_stroke->brush_preview;
  if (cached) return cached;
  const auto* board = editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return {};
  const auto& stroke = *editor_.tools_.pencil_stroke;
  auto item = std::make_shared<DrawItem>();
  item->world_matrix = affine_from(board->transform);
  auto path = std::make_shared<CanonicalPath>();
  auto entry = evaluate_appearance_entry(*editor_.tools_.drawing_brush);
  if (stroke.projective_screen_to_local) {
    const auto source = pencil_source_preview();
    if (!source) return {};
    entry.source_pressure_profile = pencil_source_fit(stroke).pressure;
    entry.path_length_table = std::make_shared<const geometry::ArcLengthTable>(
        geometry::build_arc_length_table(*source, EvaluationQuality::interactive));
    const auto parent_world = editor_.perspective.drawing_parent_world().value_or(AffineTransform{});
    entry.brush_coverage = std::make_shared<const geometry::BrushCoverage>(
        geometry::evaluate_brush(entry, *source, *entry.path_length_table, parent_world));
    auto retained = std::make_shared<const EvaluatedAppearanceEntry>(entry);
    entry.perspective_stroke = std::make_shared<const EvaluatedPerspectiveStroke>(
        EvaluatedPerspectiveStroke{source, retained, stroke.local_to_world, parent_world, {}});
    entry.brush_coverage.reset();
    item->world_matrix = {};
    item->path = pencil_projected_preview();
    if (!item->path) return {};
    item->local_bounds = item->path->bounds;
    item->appearance_program.push_back(std::move(entry));
    item->appearance_resolved = true;
    cached = item;
    return cached;
  }
  // Input preview uses a bounded polyline; release fits the editable Beziers.
  const auto count = std::min<std::size_t>(stroke.samples.size(), 2048);
  Point previous{};
  double length{}, min_x{}, min_y{}, max_x{}, max_y{};
  for (std::size_t i = 0; i < count; ++i) {
    const auto& sample = stroke.samples[i * (stroke.samples.size() - 1) / (count - 1)];
    const auto point = transform_point(stroke.screen_to_local, sample.position);
    if (i) length += std::hypot(point.x - previous.x, point.y - previous.y);
    else { min_x = max_x = point.x; min_y = max_y = point.y; }
    min_x = std::min(min_x, point.x); max_x = std::max(max_x, point.x);
    min_y = std::min(min_y, point.y); max_y = std::max(max_y, point.y);
    path->elements.push_back({i ? PathVerb::line : PathVerb::move, {point}});
    entry.source_pressure_profile.push_back({length, stroke.pressure_available ? sample.pressure : 1.0,
        sample.tilt_x,sample.tilt_y,sample.velocity,sample.roll});
    previous = point;
  }
  if (length <= 1e-9) return {};
  for (auto& knot : entry.source_pressure_profile) knot.position /= length;
  if (stroke.close_path) path->elements.push_back({PathVerb::close, {}});
  path->bounds = {min_x, min_y, max_x - min_x, max_y - min_y};
  entry.path_length_table = std::make_shared<const geometry::ArcLengthTable>(
      geometry::build_arc_length_table(*path, EvaluationQuality::interactive));
  entry.brush_coverage = std::make_shared<const geometry::BrushCoverage>(
      geometry::evaluate_brush(entry, *path, *entry.path_length_table, item->world_matrix));
  item->path = std::move(path);
  item->local_bounds = item->path->bounds;
  item->appearance_program.push_back(std::move(entry));
  item->appearance_resolved = true;
  cached = item;
  return cached;
}
std::vector<AppearanceEntrySelection> PencilCommands::brush_targets() const {
  std::vector<AppearanceEntrySelection> result;
  for (const auto& owner : editor_.session_.selection.ordered) {
    // Paint Layers take brushes through the Paint tool, not as a vector Stroke.
    if (editor_.session_.document.raster.find_paint_layer(owner)) continue;
    const AppearanceTarget target{AppearanceOwnerKind::base, owner};
    if (const auto* stroke = top_stroke(editor_.session_.document.appearance.appearance_entries(target))) result.push_back({target, stroke->id});
  }
  return result;
}
ActionResult PencilCommands::apply_brush(const AppearanceEntry& brush,
    const std::vector<AppearanceEntrySelection>& explicit_targets, bool keep_width) {
  if (!editor_.session_.document_open || brush.kind != AppearanceEntryKind::stroke || !valid_appearance_entry(brush))
    return {false, "Invalid brush or closed document"};
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto targets = explicit_targets;
  bool paint_layers{};
  if (targets.empty()) for (const auto& owner : editor_.session_.selection.ordered) {
    // Paint Layers take brushes through the Paint tool, not as a vector Stroke.
    if (candidate.raster.find_paint_layer(owner)) { paint_layers = true; continue; }
    if (!candidate.appearance.appearance_of(owner)) continue;
    const AppearanceTarget target{AppearanceOwnerKind::base, owner};
    const auto* stroke = top_stroke(candidate.appearance.appearance_entries(target));
    const auto id = stroke ? stroke->id : candidate.appearance.add_appearance_entry(target, AppearanceEntryKind::stroke);
    if (id.text().empty()) return {false, "Unable to add a Stroke to the selected object"};
    targets.push_back({target, id});
  }
  if (targets.empty()) return paint_layers ? ActionResult{true, {}} : ActionResult{false, "Select an object with an editable appearance"};
  const Document source = candidate;
  auto active_brush = brush;
  activate_brush(active_brush);
  auto patch = brush_properties(active_brush);
  // A brush changes stroke geometry/behavior, not each target's paint colors.
  patch.color.reset();
  patch.brush_secondary_color.reset();
  // Omit width entirely: each target keeps its own authored value and animation.
  if (keep_width) patch.stroke_width.reset();
  if (!candidate.appearance.set_appearance_properties(targets, patch) ||
      !prepare_appearance_parameter_animation(candidate, source, targets, patch,
          editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return {false, "Brush application rejected without partial changes"};
  std::vector<Uuid> owners;
  for (const auto& target : targets) owners.push_back(target.target.id);
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Apply Brush", before);
  return {true, {}};
}
}  // namespace vecto::core
