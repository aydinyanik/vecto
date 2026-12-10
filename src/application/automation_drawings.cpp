#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/automation_drawings.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

// API-022: describe of Drawing Layers, Drawing Layer creation through API-006's flow, and the desktop's cel, timing
// and stroke commands on an explicit layer at an explicit frame (docs/slices/API-022-drawings.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }
bool tween_kind(DrawingEditKind kind) {
  return kind >= DrawingEditKind::tween_create;
}
bool frame_context(DrawingEditKind kind) {
  if (tween_kind(kind)) return false;
  switch (kind) {
    case DrawingEditKind::expose:
    case DrawingEditKind::length:
    case DrawingEditKind::move:
    case DrawingEditKind::merge: return false;
    default: return true;
  }
}
bool takes_frames(DrawingEditKind kind) {
  return kind == DrawingEditKind::hold || kind == DrawingEditKind::length || kind == DrawingEditKind::expose_on ||
         kind == DrawingEditKind::insert_time || kind == DrawingEditKind::delete_time;
}
// Exposures as the drawing editors see them: composed where a clip plays, the source's in Edit Source.
bool has_exposure(const Document& document, const DrawingExposureRef& ref) {
  const auto sheet = drawing_sheet_for_edit(document, ref.layer);
  return sheet && std::ranges::any_of(sheet->exposures, [&](const auto& e) { return e.start == ref.start; });
}
}  // namespace

DrawingDescribeResult AutomationCommands::describe_drawings(std::span<const std::string> layers,
                                                            std::optional<std::int32_t> frame) const {
  DrawingDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (layers.empty() || layers.size() > kDrawingTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 Drawing Layers"};
    return result;
  }
  if (frame && std::abs(static_cast<std::int64_t>(*frame)) > kDrawingFrameLimit) {
    result.refusal = range("frame lies outside the drawing frame range");
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& text : layers) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) result.refused.push_back({text, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({text, {}, "duplicate"});
    else if (const auto* group = document.find_group(found->second); !group || !group->drawing_sheet)
      result.refused.push_back({text, {}, "not_applicable"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Name existing Drawing Layers; nothing was described"};
    return result;
  }
  const auto at = frame.value_or(editor_.timeline_.current_frame);
  for (const auto& id : ids) {
    const auto& group = *document.find_group(id);
    const auto sheet = *drawing_sheet_for_edit(document, id);
    DrawingLayerDescription entry;
    entry.id = id;
    entry.name = std::string(document.name_of(id));
    entry.frame = at;
    if (const auto exposed = exposed_drawing(sheet, at); !exposed.text().empty()) entry.exposed = exposed;
    entry.drawing_count = group.children.size();
    for (const auto& child : group.children) {
      if (entry.drawings.size() == kDrawingDescribedDrawings) break;
      DrawingCelDescription cel;
      cel.id = child;
      cel.name = std::string(document.name_of(child));
      cel.kind = document.raster.find_paint_layer(child) ? DrawingCelKind::paint_layer
                 : document.find_group(child)            ? DrawingCelKind::group
                                                         : DrawingCelKind::other;
      cel.role = drawing_role(sheet, child);
      cel.exposures = static_cast<std::size_t>(std::ranges::count(sheet.exposures, child, &DrawingExposure::drawing));
      entry.drawings.push_back(std::move(cel));
    }
    entry.exposure_count = sheet.exposures.size();
    const auto shown = std::min(sheet.exposures.size(), kDrawingDescribedExposures);
    entry.exposures.assign(sheet.exposures.begin(), sheet.exposures.begin() + static_cast<std::ptrdiff_t>(shown));
    for (std::size_t i = 0; i < shown; ++i) {
      const auto& exposure = sheet.exposures[i];
      if (!exposure.tween) continue;
      DrawingTweenSpanDescription span;
      span.start = exposure.start;
      span.end = drawing_tween_end(sheet, i);
      span.drawing_a = exposure.drawing;
      if (i + 1 < sheet.exposures.size()) span.drawing_b = sheet.exposures[i + 1].drawing;
      span.tween = resolved_drawing_tween(document, *exposure.tween);
      span.live = drawing_tween_live(sheet, i);
      entry.tweens.push_back(span);
    }
    if (const auto shown_frame = drawing_tween_at(document, sheet, at))
      entry.inbetween = DrawingInbetweenDescription{sheet.exposures[shown_frame->exposure].start, shown_frame->progress};
    std::tie(entry.takes, entry.active_take) = editor_.drawing_layers.drawing_takes(id);
    entry.session_exposure = editor_.tools_.drawing_session.exposure;
    result.layers.push_back(std::move(entry));
  }
  return result;
}

HierarchyReceipt AutomationCommands::create_drawing_layer(const AutomationState& expected, const CreateRequest& context) {
  return create_in_context(expected, context, false,
                           [&](CreationMode mode) { return editor_.drawing_layers.create_drawing_layer(mode); });
}

DrawingEditReceipt AutomationCommands::edit_drawings(const AutomationState& expected, const DrawingEditRequest& request) {
  auto& session = editor_.session_;
  DrawingEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  const auto kind = request.kind;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  const auto found = nodes.find(request.layer);
  const auto* group = found == nodes.end() ? nullptr : document.find_group(found->second);
  if (found == nodes.end()) receipt.refused.push_back({request.layer, {}, "not_found"});
  else if (!group || !group->drawing_sheet) receipt.refused.push_back({request.layer, {}, "not_applicable"});
  else if (document.effective_lock(found->second, LockScope::full_branch)) receipt.refused.push_back({request.layer, {}, "locked"});
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "Name an unlocked Drawing Layer; nothing changed"});
  const auto layer = found->second;
  if (std::abs(static_cast<std::int64_t>(request.frame)) > kDrawingFrameLimit)
    return finish(range("frame lies outside the drawing frame range"));
  if (takes_frames(kind) && (request.frames < 1 || request.frames > kDrawingHoldFrames))
    return finish(range("frames is 1 to 10000"));
  if (kind == DrawingEditKind::move && std::abs(static_cast<std::int64_t>(request.delta)) > kDrawingFrameLimit)
    return finish(range("delta lies outside the drawing frame range"));
  Uuid drawing;
  if (kind == DrawingEditKind::expose) {
    const auto named = nodes.find(request.drawing);
    if (named == nodes.end()) return finish(LifecycleRefusal{"not_found", "Unknown drawing " + request.drawing});
    if (document.parent_of(named->second) != layer)
      return finish(LifecycleRefusal{"not_applicable", "The drawing belongs to another Drawing Layer"});
    drawing = named->second;
  }
  if (kind == DrawingEditKind::draw) {
    if (request.raster.has_value() == request.vector.has_value()) return finish(invalid("Give exactly one raster or vector stroke"));
    if (request.raster && request.raster->kind != PaintEditKind::stroke) return finish(invalid("A raster draw is a stroke"));
    if (request.vector && (request.vector->kind != StrokeEditKind::draw || request.vector->mode != StrokeMode::pencil))
      return finish(invalid("A vector draw is a Pencil stroke"));
  }
  // Shape Tween spans (API-038) name key cel A by its exposure's start; checked here so refusals carry codes.
  std::vector<DrawingExposureRef> spans;
  if (tween_kind(kind)) {
    const auto sheet = *drawing_sheet_for_edit(document, layer);
    const auto starts = (kind == DrawingEditKind::tween_settings || kind >= DrawingEditKind::tween_paste) ? request.starts : std::vector{request.frame};
    if (starts.empty() || starts.size() > kDrawingTweenSpans) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 64 tween spans"});
    for (const auto start : starts) {
      const auto at = std::to_string(start);
      if (std::abs(static_cast<std::int64_t>(start)) > kDrawingFrameLimit) return finish(range("start lies outside the drawing frame range"));
      const auto exposure = std::ranges::find(sheet.exposures, start, &DrawingExposure::start);
      if (exposure == sheet.exposures.end()) return finish(LifecycleRefusal{"not_found", "No exposure starts at frame " + at});
      if (std::ranges::find(spans, DrawingExposureRef{layer, start}) != spans.end()) return finish(invalid("Name each span once"));
      const auto index = static_cast<std::size_t>(exposure - sheet.exposures.begin());
      if (kind == DrawingEditKind::tween_create && exposure->tween && drawing_tween_live(sheet, index))
        return finish(LifecycleRefusal{"not_applicable", "The exposure at frame " + at + " already tweens into its next cel"});
      if (kind != DrawingEditKind::tween_create && !exposure->tween)
        return finish(LifecycleRefusal{"not_applicable", "The exposure at frame " + at + " has no tween"});
      spans.push_back({layer, start});
    }
    if (kind == DrawingEditKind::tween_settings) {
      if (!request.ease_out && !request.ease_in && !request.step) return finish(invalid("Give ease_out, ease_in or step"));
      const auto unit = [](const std::optional<double>& v) { return !v || (std::isfinite(*v) && *v >= 0 && *v <= 1); };
      if (!unit(request.ease_out) || !unit(request.ease_in)) return finish(range("ease_out and ease_in are 0 to 1"));
      if (request.step && (*request.step < 1 || *request.step > kMaximumTweenStep)) return finish(range("step is 1, 2 or 3"));
    }
  }
  const auto original_frame = editor_.timeline_.current_frame;
  if (frame_context(kind)) {
    const auto& scene = editor_.timeline.active_timeline();
    if (request.frame < scene.playback_start || request.frame > scene.playback_end)
      return finish(range("The frame lies outside the scene range"));
    if (editor_.timeline_.playing) return finish(LifecycleRefusal{"busy", "Stop playback first"});
  }
  const auto selection = session.selection;
  const auto timeline_selection = editor_.timeline_.timeline_selection;
  const auto history = session.history_revision;
  std::unordered_set<Uuid> before;
  for (const auto& id : document.visible_order()) before.insert(id);
  // The desktop's cel commands act at the playhead on the selected Drawing Layers: the layer becomes the selection
  // context (API-008's pattern) and the explicit frame the playhead for this command only.
  const bool contextual = frame_context(kind);
  if (contextual) {
    session.selection.ordered = {layer};
    session.selection.primary = layer;
    session.selection.range_anchor = layer;
    session.selection.view_nodes.clear();
  }
  ActionResult result{true, {}};
  Refusal inner;  // a stroke's own refusal (API-012/021 codes)
  if (contextual && request.frame != original_frame) result = editor_.timeline.set_current_frame(request.frame);
  auto& commands = editor_.drawing_layers;
  if (result.ok) switch (kind) {
    case DrawingEditKind::new_cel: result = commands.new_drawing_cel(); break;
    case DrawingEditKind::duplicate: result = commands.duplicate_drawing_cel(); break;
    case DrawingEditKind::clear: result = commands.clear_drawing_cel(); break;
    case DrawingEditKind::blank: result = commands.insert_drawing_blank(); break;
    case DrawingEditKind::remove: result = commands.remove_drawing_assignment(); break;
    case DrawingEditKind::make_unique: result = commands.make_drawing_unique(); break;
    case DrawingEditKind::expose: result = commands.expose_drawing_at(layer, request.frame, drawing); break;
    case DrawingEditKind::hold: result = commands.set_drawing_hold(request.frames); break;
    case DrawingEditKind::length: result = commands.set_drawing_exposure_length(layer, request.frame, request.frames); break;
    case DrawingEditKind::move: result = commands.move_drawing_exposure(layer, request.frame, request.delta, request.copy); break;
    case DrawingEditKind::merge: result = commands.merge_drawing_holds(layer, request.frame); break;
    case DrawingEditKind::expose_on: result = commands.expose_drawings_on(request.frames); break;
    case DrawingEditKind::insert_time:
    case DrawingEditKind::delete_time: {
      // Only this layer's row: the Timeline's exposure/key/track selection stays out of the command.
      auto& rows = editor_.timeline_.timeline_selection;
      rows.exposures.clear(); rows.keys.clear(); rows.primary_key.reset(); rows.tracks.clear();
      result = kind == DrawingEditKind::insert_time ? commands.insert_timeline_time(request.frames)
                                                    : commands.delete_timeline_time(request.frames);
      rows = timeline_selection;
      std::erase_if(rows.exposures, [&](const auto& ref) { return !has_exposure(session.document, ref); });
      break;
    }
    case DrawingEditKind::tween_create: result = commands.create_drawing_tween(layer, request.frame); break;
    case DrawingEditKind::tween_remove: {
      // Remove Tween acts on the Timeline's selected exposures: only this span, for the command only.
      auto& rows = editor_.timeline_.timeline_selection;
      rows.exposures = spans; rows.keys.clear(); rows.primary_key.reset(); rows.tracks.clear();
      result = commands.remove_drawing_tweens();
      rows = timeline_selection;
      std::erase_if(rows.exposures, [&](const auto& ref) { return !has_exposure(session.document, ref); });
      break;
    }
    case DrawingEditKind::tween_copy: result = commands.copy_drawing_tween(spans.front()); break;
    case DrawingEditKind::tween_paste: result = commands.paste_drawing_tweens(spans); break;
    case DrawingEditKind::tween_unlink: result = commands.link_drawing_tweens(spans, std::nullopt); break;
    case DrawingEditKind::tween_link: {
      const auto source = nodes.find(request.source_layer);
      result = source == nodes.end() ? ActionResult{false, "Unknown source Drawing Layer"} :
          commands.link_drawing_tweens(spans, DrawingExposureRef{source->second, request.source_start});
      break;
    }
    case DrawingEditKind::tween_settings:
      result = commands.set_drawing_tweens(spans, request.ease_out, request.ease_in, request.step);
      break;
    case DrawingEditKind::draw:
      if (request.raster) {
        auto stroke = *request.raster;
        stroke.layer = std::string(layer.text());
        const auto native = edit_paint(state(), stroke);
        inner = native.refusal;
        receipt.refused = native.refused;
      } else {
        const auto native = edit_strokes(state(), *request.vector);
        inner = native.refusal;
        receipt.refused = native.refused;
      }
      result.ok = !inner;
      break;
  }
  // The caller's playhead always returns.
  if (editor_.timeline_.current_frame != original_frame) (void)editor_.timeline.set_current_frame(original_frame);
  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    session.selection = selection;  // a refused command, or one that changed nothing: the caller's selection stays
    editor_.timeline_.timeline_selection = timeline_selection;
    if (inner) return finish(std::move(inner));
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  // Undo returns to the caller's selection, not the command's context.
  if (!session.undo.empty()) {
    session.undo.back().before.selection = selection;
    session.undo.back().before.timeline_selection = timeline_selection;
  }
  if (session.selection != selection) ++session.selection_intent_generation;
  for (const auto& id : session.document.visible_order())
    if (!before.contains(id)) receipt.created.push_back(id);
  receipt.committed = true;
  receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
