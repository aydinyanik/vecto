#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/animation_clip_sheets.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

bool locked(const Document& document, const Uuid& layer) {
  return document.effective_lock(layer, LockScope::hierarchy) || document.effective_lock(layer, LockScope::full_branch);
}

std::optional<std::size_t> exposure_index(const DrawingSheetIntent& sheet, std::int32_t start) {
  const auto index = drawing_exposure_at(sheet, start);
  return index && sheet.exposures[*index].start == start ? index : std::nullopt;
}

// A drawing holding vector artwork: something besides Groups and Paint Layers.
bool vector_drawing(const Document& document, const Uuid& id) {
  const auto kind = document.node_kind(id);
  if (kind && *kind != NodeKind::group && *kind != NodeKind::paint_layer) return true;
  const auto* children = document.children_of(id);
  return children && std::ranges::any_of(*children, [&](const Uuid& child) { return vector_drawing(document, child); });
}

// Gives exposure `index` a tween into its next cel; an existing tween keeps its settings.
bool add_tween(DrawingSheetIntent& sheet, std::size_t index) {
  auto& exposure = sheet.exposures[index];
  if (!exposure.tween) exposure.tween = DrawingTween{make_uuid_v7()};
  if (drawing_tween_live(sheet, index)) return true;
  exposure.tween.reset();
  return false;
}

std::optional<Uuid> owning_layer(const Document& document, const Uuid& id) {
  for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
    if (drawing_sheet_for_edit(document, *cursor)) return cursor;
  return std::nullopt;
}
}  // namespace

ActionResult DrawingLayerCommands::create_drawing_tweens() {
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Create Tween", [&](Document& candidate, const std::vector<Uuid>& layers, const std::vector<Uuid>&) {
    std::size_t created{}, raster{};
    for (const auto& layer : layers) {
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      std::vector<std::size_t> selected;
      for (const auto& ref : refs)
        if (ref.layer == layer)
          if (const auto index = exposure_index(sheet, ref.start)) selected.push_back(*index);
      if (selected.empty())
        if (const auto index = drawing_exposure_at(sheet, sheet_frame(candidate, layer))) selected.push_back(*index);
      std::ranges::sort(selected);
      // A lone cel with nothing to tween into is the second key cel of the cel before it.
      if (auto probe = sheet; selected.size() == 1 && selected.front() > 0 && !add_tween(probe, selected.front()))
        selected = {selected.front() - 1};
      for (const auto index : selected) {
        // Several selected cells tween each into the next selected one; a lone cell into its next.
        if (selected.size() != 1 && !std::ranges::binary_search(selected, index + 1)) continue;
        if (index + 1 < sheet.exposures.size() && (!vector_drawing(candidate, sheet.exposures[index].drawing) ||
                                                   !vector_drawing(candidate, sheet.exposures[index + 1].drawing))) {
          ++raster;
          continue;
        }
        if (add_tween(sheet, index)) ++created;
      }
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (created) return std::string{};
    return raster ? std::string{"Tweens morph vector artwork: these cels hold only Paint Layers"}
                  : std::string{"Select two cels of different drawings"};
  });
}

ActionResult DrawingLayerCommands::create_drawing_tween(const Uuid& layer, std::int32_t start) {
  return edit_drawing_layers("Create Tween", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    const auto index = exposure_index(sheet, start);
    if (index && *index + 1 < sheet.exposures.size() && (!vector_drawing(candidate, sheet.exposures[*index].drawing) ||
                                                         !vector_drawing(candidate, sheet.exposures[*index + 1].drawing)))
      return std::string{"Tweens morph vector artwork: these cels hold only Paint Layers"};
    if (!index || !add_tween(sheet, *index)) return std::string{"A later cel must show another drawing"};
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

ActionResult DrawingLayerCommands::remove_drawing_tweens() {
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Remove Tween", [&](Document& candidate, const std::vector<Uuid>& layers, const std::vector<Uuid>&) {
    std::size_t removed{};
    for (const auto& layer : layers) {
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      std::vector<std::int32_t> starts;
      for (const auto& ref : refs)
        if (ref.layer == layer) starts.push_back(ref.start);
      if (starts.empty())
        if (const auto span = drawing_tween_span(layer, sheet_frame(candidate, layer))) starts.push_back(span->start);
      for (const auto start : starts)
        if (const auto index = exposure_index(sheet, start); index && sheet.exposures[*index].tween) {
          sheet.exposures[*index].tween.reset();
          ++removed;
        }
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    return removed ? std::string{} : std::string{"No selected cel has a tween"};
  });
}

bool DrawingLayerCommands::has_tween_clipboard() const { return editor_.timeline_.tween_clipboard.has_value(); }

ActionResult DrawingLayerCommands::copy_drawing_tween(const DrawingExposureRef& source) {
  const auto& document = editor_.session_.document;
  const auto sheet = drawing_sheet_for_edit(document, source.layer);
  const auto index = sheet ? exposure_index(*sheet, source.start) : std::nullopt;
  if (!index || !sheet->exposures[*index].tween) return failure("Select one source tween");
  auto value = resolved_drawing_tween(document, *sheet->exposures[*index].tween);
  value.easing_layer = {}; value.easing_source = {};
  editor_.timeline_.tween_clipboard = value;
  return success();
}

ActionResult DrawingLayerCommands::paste_drawing_tweens(const std::vector<DrawingExposureRef>& targets) {
  if (!editor_.timeline_.tween_clipboard) return failure("Copy a tween first");
  const auto copied = *editor_.timeline_.tween_clipboard;
  if (targets.empty()) return failure("Select target tweens");
  if (editor_.session_.transaction || editor_.session_.text_edit || !editor_.session_.document_open) return failure("Finish the active gesture first");
  auto candidate = editor_.session_.document;
  for (const auto& ref : targets) {
    const auto current = drawing_sheet_for_edit(candidate, ref.layer);
    const auto index = current ? exposure_index(*current, ref.start) : std::nullopt;
    if (!index || !current->exposures[*index].tween || locked(candidate, ref.layer)) return failure("A target tween is unavailable or locked");
    auto sheet = *current;
    auto& target = *sheet.exposures[*index].tween;
    target.ease_in = copied.ease_in; target.ease_out = copied.ease_out;
    target.easing_layer = {}; target.easing_source = {};
    if (auto refusal = candidate.set_drawing_sheet(ref.layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  }
  if (candidate == editor_.session_.document) return success();
  auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history("Paste Tween", std::move(before));
  return success();
}

ActionResult DrawingLayerCommands::link_drawing_tweens(const std::vector<DrawingExposureRef>& targets,
                                                      std::optional<DrawingExposureRef> source) {
  if (targets.empty()) return failure("Select target tweens");
  if (editor_.session_.transaction || editor_.session_.text_edit || !editor_.session_.document_open) return failure("Finish the active gesture first");
  const auto& document = editor_.session_.document;
  std::optional<DrawingTween> source_value;
  if (source) {
    const auto sheet = drawing_sheet_for_edit(document, source->layer);
    const auto index = sheet ? exposure_index(*sheet, source->start) : std::nullopt;
    if (!index || !sheet->exposures[*index].tween) return failure("Pick a source tween");
    source_value = *sheet->exposures[*index].tween;
  }
  auto candidate = document;
  for (const auto& ref : targets) {
    const auto current = drawing_sheet_for_edit(document, ref.layer);
    const auto index = current ? exposure_index(*current, ref.start) : std::nullopt;
    if (!index || !current->exposures[*index].tween || locked(document, ref.layer)) return failure("A target tween is unavailable or locked");
    auto sheet = *drawing_sheet_for_edit(candidate, ref.layer);
    auto& target = *sheet.exposures[*index].tween;
    const auto effective = resolved_drawing_tween(document, source_value ? *source_value : target);
    if (source) {
      if (document.owning_artboard(source->layer) != document.owning_artboard(ref.layer)) return failure("Link tweens in the same artboard");
      auto cursor = *source_value;
      auto cursor_layer = source->layer;
      for (int depth = 0;; ++depth) {
        if ((cursor_layer == ref.layer && cursor.id == target.id) || depth == 64) return failure("Tween easing links cannot form a cycle");
        if (cursor.easing_source.text().empty()) break;
        const auto parent = drawing_sheet_for_edit(candidate, cursor.easing_layer);
        if (!parent) break;
        const auto found = std::ranges::find_if(parent->exposures, [&](const auto& e) { return e.tween && e.tween->id == cursor.easing_source; });
        if (found == parent->exposures.end()) break;
        cursor_layer = cursor.easing_layer;
        cursor = *found->tween;
      }
    }
    target.ease_in = effective.ease_in; target.ease_out = effective.ease_out;
    target.easing_layer = source ? source->layer : Uuid{};
    target.easing_source = source_value ? source_value->id : Uuid{};
    if (auto refusal = candidate.set_drawing_sheet(ref.layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  }
  if (candidate == document) return success();
  auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history(source ? "Link Tween" : "Unlink Tween", std::move(before));
  return success();
}

ActionResult DrawingLayerCommands::set_drawing_tweens(const std::vector<DrawingExposureRef>& spans,
    std::optional<double> ease_out, std::optional<double> ease_in, std::optional<std::int32_t> step) {
  if (spans.empty()) return failure("Select a tween span");
  const auto unit = [](const std::optional<double>& v) { return !v || (std::isfinite(*v) && *v >= 0 && *v <= 1); };
  if (!unit(ease_out) || !unit(ease_in) || (step && (*step < 1 || *step > kMaximumTweenStep)))
    return failure("Tween settings are out of range");
  if (!editor_.session_.document_open || editor_.session_.text_edit) return failure("Tween edits require an open document");
  auto candidate = editor_.session_.document;
  for (const auto& span : spans) {
    const auto current = drawing_sheet_for_edit(candidate, span.layer);
    if (!current) return failure("Drawing Layer is unavailable");
    if (locked(candidate, span.layer)) return failure("The Drawing Layer is locked");
    auto sheet = *current;
    const auto index = exposure_index(sheet, span.start);
    if (!index || !sheet.exposures[*index].tween) return failure("The tween span is unavailable");
    auto& tween = *sheet.exposures[*index].tween;
    if ((ease_out || ease_in) && !tween.easing_source.text().empty()) return failure("Unlink this tween before editing its easing");
    tween.ease_out = ease_out.value_or(tween.ease_out);
    tween.ease_in = ease_in.value_or(tween.ease_in);
    tween.step = step.value_or(tween.step);
    if (auto refusal = candidate.set_drawing_sheet(span.layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  }
  if (candidate == editor_.session_.document) return success();
  // Inside a scrub transaction the edit streams; the transaction makes the undo step.
  auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional{editor_.snapshot()};
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (before) editor_.push_history("Tween Settings", std::move(*before));
  return success();
}

std::optional<DrawingExposureRef> DrawingLayerCommands::drawing_tween_span(const Uuid& layer, std::int32_t frame) const {
  const auto sheet = drawing_sheet_for_edit(editor_.session_.document, layer);
  if (!sheet) return std::nullopt;
  if (const auto span = drawing_tween_span_at(*sheet, frame)) return DrawingExposureRef{layer, sheet->exposures[*span].start};
  // On key cel B: the tween ending here.
  const auto index = drawing_exposure_at(*sheet, frame);
  if (index && *index > 0 && sheet->exposures[*index].start == frame && sheet->exposures[*index - 1].tween &&
      drawing_tween_end(*sheet, *index - 1) == frame)
    return DrawingExposureRef{layer, sheet->exposures[*index - 1].start};
  return std::nullopt;
}

void DrawingLayerCommands::open_tween_bar(const Uuid& layer) {
  if (!drawing_sheet_for_edit(editor_.session_.document, layer) || editor_.timeline_.tween_bar == layer) return;
  editor_.timeline_.tween_bar = layer;
  // The A/B ghosts use the session's onion opacities and tints, even with onion skin off.
  editor_.evaluation_.evaluator().set_onion(editor_.tools_.drawing_session);
  editor_.evaluation_.evaluator().set_tween_display(layer);
  editor_.evaluate();
}

void DrawingLayerCommands::close_tween_bar() {
  if (!editor_.timeline_.tween_bar) return;
  editor_.timeline_.tween_bar.reset();
  editor_.evaluation_.evaluator().set_tween_display({});
  editor_.evaluate();
}

std::optional<Uuid> DrawingLayerCommands::tween_bar_layer() const noexcept {
  const auto& layer = editor_.timeline_.tween_bar;
  return layer && drawing_sheet_for_edit(editor_.session_.document, *layer) ? layer : std::nullopt;
}

void DrawingLayerCommands::set_tween_match_lines(bool shown) noexcept { editor_.timeline_.tween_match_lines = shown; }

bool DrawingLayerCommands::tween_match_lines() const noexcept { return editor_.timeline_.tween_match_lines; }

bool DrawingLayerCommands::drawing_tween_inbetween(const Uuid& selected) const {
  const auto layer = owning_layer(editor_.session_.document, selected);
  return layer && drawing_tween_at(*drawing_sheet_for_edit(editor_.session_.document, *layer),
                                   sheet_frame(editor_.session_.document, *layer));
}

}  // namespace vecto::core
