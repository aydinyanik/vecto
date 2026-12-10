#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/animation_clip_sheets.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

bool locked(const Document& document, const Uuid& layer) {
  return document.effective_lock(layer, LockScope::hierarchy) || document.effective_lock(layer, LockScope::full_branch);
}

std::optional<DrawingExposure> find_exposure(const Document& document, const DrawingExposureRef& ref) {
  const auto sheet = drawing_sheet_for_edit(document, ref.layer);
  if (!sheet) return std::nullopt;
  const auto index = drawing_exposure_at(*sheet, ref.start);
  return index && sheet->exposures[*index].start == ref.start ? std::optional{sheet->exposures[*index]} : std::nullopt;
}

// Selected exposures grouped by layer, in sheet order; empty when one is missing.
std::map<std::string, std::pair<Uuid, std::vector<DrawingExposure>>> grouped(
    const Document& document, const std::vector<DrawingExposureRef>& refs, bool& valid) {
  std::map<std::string, std::pair<Uuid, std::vector<DrawingExposure>>> layers;
  valid = true;
  for (const auto& ref : refs) {
    const auto exposure = find_exposure(document, ref);
    if (!exposure) { valid = false; return {}; }
    auto& entry = layers[ref.layer.text()];
    entry.first = ref.layer;
    entry.second.push_back(*exposure);
  }
  for (auto& [key, entry] : layers) std::ranges::sort(entry.second, {}, &DrawingExposure::start);
  return layers;
}

// Mirrors one key in time: incoming and outgoing tangents trade places.
void mirror_key(AnimationKeyEdit& edit, double offset) {
  edit.frame = offset - edit.frame;
  auto& tangents = edit.tangents;
  std::swap(tangents.incoming, tangents.outgoing);
  tangents.incoming = -tangents.incoming;
  tangents.outgoing = -tangents.outgoing;
  std::swap(tangents.incoming_weight, tangents.outgoing_weight);
  // Exact controls store positive time reach and signed value offset.
  std::swap(tangents.incoming_control, tangents.outgoing_control);
}

std::optional<AnimationKeyEdit> key_edit(const Document& document, const TrackKeyRef& ref) {
  const auto* track = document.find_container_animation_track(ref.track);
  if (!track) return std::nullopt;
  const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
  if (key == track->keys.end()) return std::nullopt;
  return AnimationKeyEdit{ref, key->frame, key->value, key->tangents};
}

// Shifts every key of `tracks` at or after `frame` by `delta`; with `remove`,
// keys in [frame, frame + remove) are deleted first.
bool shift_track_keys(Document& candidate, const std::vector<Uuid>& tracks, double frame, double delta,
                      std::int32_t remove = 0) {
  std::vector<TrackKeyRef> doomed;
  std::vector<KeyMove> moves;
  for (const auto& id : tracks) {
    const auto* track = candidate.find_container_animation_track(id);
    if (!track) return false;
    for (const auto& key : track->keys) {
      if (key.frame < frame) continue;
      if (key.frame < frame + remove) doomed.push_back({id, key.id});
      else moves.push_back({{id, key.id}, key.frame + delta});
    }
  }
  if (!doomed.empty() && !candidate.delete_animation_keys(doomed)) return false;
  return moves.empty() || candidate.move_animation_keys(moves, false);
}
// Moves a block of touching exposures by `delta`. The frames it leaves go to the
// hold it touched on the side it moves away from, when there is one.
bool roll_block(DrawingSheetIntent& sheet, const std::vector<DrawingExposure>& block, std::int32_t delta,
                std::vector<std::int32_t>& placed) {
  const auto start = block.front().start, end = block.back().end;
  for (const auto& exposure : block) remove_drawing_exposure(sheet, exposure.start, exposure.end);
  if (const auto above = drawing_exposure_at(sheet, start - 1); delta > 0 && above && sheet.exposures[*above].end == start)
    sheet.exposures[*above].end = std::min(end, start + delta);
  if (const auto below = drawing_exposure_at(sheet, end); delta < 0 && below && sheet.exposures[*below].start == end)
    sheet.exposures[*below].start = std::max(start, end + delta);
  for (const auto& exposure : block) {
    if (!assign_drawing_exposure(sheet, {exposure.start + delta, exposure.end + delta, exposure.drawing, exposure.tween}))
      return false;
    placed.push_back(exposure.start + delta);
  }
  return true;
}

// Joins touching holds of one drawing around `frames`, returning the starts of the exposures now covering them.
std::vector<std::int32_t> join_at(DrawingSheetIntent& sheet, const std::vector<std::int32_t>& frames) {
  for (const auto frame : frames) join_drawing_holds(sheet, frame);
  std::vector<std::int32_t> starts;
  for (const auto frame : frames)
    if (const auto index = drawing_exposure_at(sheet, frame); index && std::ranges::find(starts, sheet.exposures[*index].start) == starts.end())
      starts.push_back(sheet.exposures[*index].start);
  return starts;
}
}  // namespace

ActionResult DrawingLayerCommands::stream_roll_selected_exposures(std::int32_t delta) {
  auto& transaction = editor_.session_.transaction;
  if (!transaction || !transaction->key_selection) return failure("Moving cells requires a key transaction");
  const auto& source = transaction->before.document;
  bool valid{};
  const auto layers = grouped(source, transaction->key_selection->exposures, valid);
  if (!valid) return failure("A selected exposure is unavailable");
  // Sheets come from the transaction's start; the document is the current one, so
  // every step publishes a new revision. No motion restores the start.
  Document candidate = editor_.session_.document;
  std::vector<DrawingExposureRef> result;
  for (const auto& [key, entry] : layers) {
    const auto& [layer, exposures] = entry;
    if (locked(candidate, layer)) return failure("The Drawing Layer is locked");
    auto sheet = *drawing_sheet_for_edit(source, layer);
    if (delta == 0) {
      for (const auto& exposure : exposures) result.push_back({layer, exposure.start});
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
      continue;
    }
    std::vector<std::vector<DrawingExposure>> blocks;
    for (const auto& exposure : exposures)
      if (!blocks.empty() && blocks.back().back().end == exposure.start) blocks.back().push_back(exposure);
      else blocks.push_back({exposure});
    // A block moving down goes first, so the one above lands on its new layout.
    if (delta > 0) std::ranges::reverse(blocks);
    std::vector<std::int32_t> placed;
    for (const auto& block : blocks)
      if (!roll_block(sheet, block, delta, placed)) return failure("The cells would leave the frame range");
    const auto starts = join_at(sheet, placed);
    if (!valid_drawing_sheet(sheet)) return failure("Moving the cells was rejected");
    if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
    for (const auto start : starts) result.push_back({layer, start});
  }
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.exposures = std::move(result);
  editor_.evaluate();
  return success();
}

ActionResult DrawingLayerCommands::roll_hold_end(const Uuid& layer, std::int32_t start, std::int32_t end) {
  return edit_drawing_layers("Hold Length", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    const auto index = drawing_exposure_at(sheet, start);
    if (!index || sheet.exposures[*index].start != start) return std::string{"The hold is unavailable"};
    const auto exposure = sheet.exposures[*index];
    end = std::max(end, start + 1);
    if (end > exposure.end) {
      if (!assign_drawing_exposure(sheet, exposure.end, end, exposure.drawing)) return std::string{"The hold would leave the frame range"};
    } else if (end < exposure.end) {
      sheet.exposures[*index].end = end;
      if (*index + 1 < sheet.exposures.size() && sheet.exposures[*index + 1].start == exposure.end) sheet.exposures[*index + 1].start = end;
    }
    join_drawing_holds(sheet, start);
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

ActionResult DrawingLayerCommands::close_selected_exposures() {
  if (editor_.timeline_.timeline_selection.exposures.empty()) return failure("Select cells first");
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Delete Cells", [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    bool valid{};
    for (const auto& [key, entry] : grouped(candidate, refs, valid)) {
      auto sheet = *drawing_sheet_for_edit(candidate, entry.first);
      // Touching selected cells leave as one block, so none takes another's frames.
      for (std::size_t first = 0; first < entry.second.size();) {
        auto last = first;
        while (last + 1 < entry.second.size() && entry.second[last + 1].start == entry.second[last].end) ++last;
        const auto start = entry.second[first].start, end = entry.second[last].end;
        const auto above = drawing_exposure_at(sheet, start - 1);
        drop_drawing_tween_into(sheet, start);
        remove_drawing_exposure(sheet, start, end);
        if (above && sheet.exposures[*above].end == start) {
          sheet.exposures[*above].end = end;
          join_drawing_holds(sheet, start);
        }
        first = last + 1;
      }
      if (auto refusal = candidate.set_drawing_sheet(entry.first, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!valid) return std::string{"A selected exposure is unavailable"};
    editor_.timeline_.timeline_selection.exposures.clear();
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::join_selected_holds() {
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Join Holds", [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    bool valid{}, joined{};
    std::vector<DrawingExposureRef> result;
    for (const auto& [key, entry] : grouped(candidate, refs, valid)) {
      auto sheet = *drawing_sheet_for_edit(candidate, entry.first);
      const auto count = sheet.exposures.size();
      std::vector<std::int32_t> starts;
      for (const auto& exposure : entry.second) starts.push_back(exposure.start);
      for (const auto start : join_at(sheet, starts)) result.push_back({entry.first, start});
      joined |= sheet.exposures.size() != count;
      if (auto refusal = candidate.set_drawing_sheet(entry.first, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!valid) return std::string{"A selected exposure is unavailable"};
    if (!joined) return std::string{"No selected cell touches a hold of the same drawing"};
    editor_.timeline_.timeline_selection.exposures = std::move(result);
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::blank_selected_exposures() {
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Blank Cells", [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    bool valid{};
    std::vector<DrawingExposureRef> result;
    for (const auto& [key, entry] : grouped(candidate, refs, valid)) {
      auto sheet = *drawing_sheet_for_edit(candidate, entry.first);
      std::vector<std::int32_t> starts;
      for (const auto& exposure : entry.second) {
        if (!assign_drawing_exposure(sheet, exposure.start, exposure.end, {})) return std::string{"Blank Cells was rejected"};
        starts.push_back(exposure.start);
      }
      for (const auto start : join_at(sheet, starts)) result.push_back({entry.first, start});
      if (auto refusal = candidate.set_drawing_sheet(entry.first, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!valid) return std::string{"A selected exposure is unavailable"};
    editor_.timeline_.timeline_selection.exposures = std::move(result);
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::fill_selected_gaps() {
  const auto refs = editor_.timeline_.timeline_selection.exposures;
  return edit_timing("Fill Gaps", [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    bool valid{}, filled{};
    for (const auto& [key, entry] : grouped(candidate, refs, valid)) {
      auto sheet = *drawing_sheet_for_edit(candidate, entry.first);
      for (const auto& exposure : entry.second) {
        const auto index = drawing_exposure_at(sheet, exposure.start);
        if (!index || *index + 1 >= sheet.exposures.size() || sheet.exposures[*index + 1].start == sheet.exposures[*index].end) continue;
        sheet.exposures[*index].end = sheet.exposures[*index + 1].start;
        join_drawing_holds(sheet, exposure.start);
        filled = true;
      }
      if (auto refusal = candidate.set_drawing_sheet(entry.first, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!valid) return std::string{"A selected exposure is unavailable"};
    return filled ? std::string{} : std::string{"No gap follows the selected cells"};
  });
}

std::optional<std::vector<DrawingExposureRef>> DrawingLayerCommands::place_selected_exposures(
    Document& candidate, const Document& source, const std::vector<DrawingExposureRef>& refs,
    std::int64_t offset, bool mirror, bool copy, std::string* refusal) {
  bool valid{};
  const auto layers = grouped(source, refs, valid);
  if (!valid) return std::nullopt;
  std::vector<DrawingExposureRef> result;
  for (const auto& [key, entry] : layers) {
    const auto& [layer, exposures] = entry;
    if (locked(candidate, layer)) return std::nullopt;
    auto sheet = *drawing_sheet_for_edit(source, layer);
    if (!copy)
      for (const auto& exposure : exposures) remove_drawing_exposure(sheet, exposure.start, exposure.end);
    std::vector<std::int32_t> placed;
    if (!place_drawing_exposures(sheet, exposures, offset, mirror, &placed)) return std::nullopt;
    if (auto written = candidate.set_drawing_sheet(layer, std::move(sheet)); !written.empty()) {
      if (refusal) *refusal = std::move(written);
      return std::nullopt;
    }
    for (const auto start : placed) result.push_back({layer, start});
  }
  return result;
}

std::optional<std::pair<double, double>> DrawingLayerCommands::timing_selection_span() const {
  std::optional<std::pair<double, double>> span;
  const auto extend = [&](double first, double last) {
    span = span ? std::pair{std::min(span->first, first), std::max(span->second, last)} : std::pair{first, last};
  };
  for (const auto& ref : editor_.timeline_.timeline_selection.keys)
    if (const auto edit = key_edit(editor_.session_.document, ref)) extend(edit->frame, edit->frame);
  for (const auto& ref : editor_.timeline_.timeline_selection.exposures)
    if (const auto exposure = find_exposure(editor_.session_.document, ref)) extend(exposure->start, exposure->end - 1);
  return span;
}

ActionResult DrawingLayerCommands::select_drawing_exposure(const DrawingExposureRef& ref, SelectionGesture gesture) {
  if (editor_.session_.transaction) return failure("Finish the active gesture first");
  if (!find_exposure(editor_.session_.document, ref)) return failure("The exposure is unavailable");
  close_tween_bar();  // selecting a cel closes the Tween bar
  auto& exposures = editor_.timeline_.timeline_selection.exposures;
  if (gesture == SelectionGesture::replace) {
    editor_.timeline_.timeline_selection.keys.clear();
    editor_.timeline_.timeline_selection.primary_key.reset();
    exposures = {ref};
  } else if (gesture == SelectionGesture::toggle && std::ranges::find(exposures, ref) != exposures.end()) {
    std::erase(exposures, ref);
  } else if (std::ranges::find(exposures, ref) == exposures.end()) {
    exposures.push_back(ref);
  }
  return success();
}

void DrawingLayerCommands::prune_exposure_selection() {
  std::erase_if(editor_.timeline_.timeline_selection.exposures, [&](const auto& ref) { return !find_exposure(editor_.session_.document, ref); });
}

ActionResult DrawingLayerCommands::edit_timing(std::string label,
    const std::function<std::string(Document&, const std::vector<Uuid>& layers, const std::vector<Uuid>& tracks)>& edit) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return failure("Timing commands require an idle, open document");
  std::vector<Uuid> layers, tracks;
  for (const auto& ref : editor_.timeline_.timeline_selection.exposures)
    if (std::ranges::find(layers, ref.layer) == layers.end()) layers.push_back(ref.layer);
  for (const auto& ref : editor_.timeline_.timeline_selection.keys)
    if (std::ranges::find(tracks, ref.track) == tracks.end()) tracks.push_back(ref.track);
  if (layers.empty() && tracks.empty()) {
    layers = selected_drawing_layers();
    tracks = editor_.timeline_.timeline_selection.tracks;
  }
  if (layers.empty() && tracks.empty()) return failure("Select exposures, keys or a Drawing Layer first");
  for (const auto& layer : layers)
    if (!drawing_sheet_for_edit(editor_.session_.document, layer)) return failure("Drawing Layer is unavailable");
    else if (locked(editor_.session_.document, layer)) return failure("The Drawing Layer is locked");
  Document candidate = editor_.session_.document;
  const auto before = editor_.snapshot();
  const auto selection = editor_.timeline_.timeline_selection;
  if (const auto error = edit(candidate, layers, tracks); !error.empty()) {
    editor_.timeline_.timeline_selection = selection;
    return failure(error);
  }
  editor_.session_.document = std::move(candidate);
  prune_exposure_selection();
  std::erase_if(editor_.timeline_.timeline_selection.keys, [&](const auto& ref) { return !key_edit(editor_.session_.document, ref); });
  if (editor_.timeline_.timeline_selection.primary_key && std::ranges::find(editor_.timeline_.timeline_selection.keys, *editor_.timeline_.timeline_selection.primary_key) ==
      editor_.timeline_.timeline_selection.keys.end()) editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.repair_selection();
  follow_drawing_selection();
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history(std::move(label), before);
  return success();
}

ActionResult DrawingLayerCommands::insert_timeline_time(std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Insert 1 to 10000 frames");
  const auto at = editor_.timeline_.current_frame;
  return edit_timing("Insert Time", [&](Document& candidate, const std::vector<Uuid>& layers, const std::vector<Uuid>& tracks) {
    for (const auto& layer : layers) {
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      if (!insert_drawing_time(sheet, at, frames)) return std::string{"Exposures would leave the frame range"};
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!shift_track_keys(candidate, tracks, at, frames)) return std::string{"Keys cannot move there"};
    // Selected items at or after the insertion point move with it.
    for (auto& ref : editor_.timeline_.timeline_selection.exposures) if (ref.start >= at) ref.start += frames;
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::delete_timeline_time(std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Delete 1 to 10000 frames");
  const auto at = editor_.timeline_.current_frame;
  return edit_timing("Delete Time", [&](Document& candidate, const std::vector<Uuid>& layers, const std::vector<Uuid>& tracks) {
    for (const auto& layer : layers) {
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      remove_drawing_time(sheet, at, at + frames);
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!shift_track_keys(candidate, tracks, at, -frames, frames)) return std::string{"Keys cannot move there"};
    for (auto& ref : editor_.timeline_.timeline_selection.exposures)
      if (ref.start >= at + frames) ref.start -= frames;
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::copy_timeline_selection(std::string label, std::int32_t count, bool ping_pong) {
  const auto span = timing_selection_span();
  if (!span) return failure("Select exposures or keys first");
  const auto first = std::int64_t(std::floor(span->first)), last = std::int64_t(std::floor(span->second));
  // Ping-pong turns on the last drawing (one frame for keys) without repeating it.
  std::int64_t turn = 1;
  if (ping_pong && !editor_.timeline_.timeline_selection.exposures.empty()) {
    turn = std::numeric_limits<std::int64_t>::max();
    bool valid{};
    for (const auto& [key, entry] : grouped(editor_.session_.document, editor_.timeline_.timeline_selection.exposures, valid))
      turn = std::min<std::int64_t>(turn, entry.second.back().end - entry.second.back().start);
    if (!valid) return failure("A selected exposure is unavailable");
  }
  const auto length = ping_pong ? last - turn + 1 - first : last - first + 1;
  if (length < 1) return failure("Select more than one drawing or frame");
  if (length * count > 10000000) return failure("The copies would leave the frame range");
  const auto keys = editor_.timeline_.timeline_selection.keys;
  const auto exposures = editor_.timeline_.timeline_selection.exposures;
  return edit_timing(std::move(label), [&](Document& candidate, const std::vector<Uuid>& layers, const std::vector<Uuid>& tracks) {
    const auto at = std::int32_t(last + 1), inserted = std::int32_t(length * count);
    for (const auto& layer : layers) {
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      if (!insert_drawing_time(sheet, at, inserted)) return std::string{"The copies would leave the frame range"};
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    if (!shift_track_keys(candidate, tracks, at, inserted)) return std::string{"Keys cannot move there"};
    // Sources are read from the original document; the inserted time keeps them in place.
    std::vector<DrawingExposureRef> sources;
    for (const auto& ref : exposures) {
      const auto exposure = find_exposure(editor_.session_.document, ref);
      if (!exposure) return std::string{"A selected exposure is unavailable"};
      if (ping_pong && exposure->start > last - turn) continue;
      sources.push_back(ref);
    }
    auto selected = exposures;
    std::vector<TrackKeyRef> selected_keys = keys;
    for (std::int32_t copy = 1; copy <= count; ++copy) {
      const auto offset = ping_pong ? 2 * last - turn + 2 : copy * length;
      for (const auto& ref : sources) {
        auto exposure = *find_exposure(editor_.session_.document, ref);
        // Ping-pong sources stop at the turn.
        if (ping_pong) exposure.end = std::int32_t(std::min<std::int64_t>(exposure.end, last - turn + 1));
        auto sheet = *drawing_sheet_for_edit(candidate, ref.layer);
        std::vector<std::int32_t> placed;
        if (!place_drawing_exposures(sheet, {exposure}, offset, ping_pong, &placed))
          return std::string{"The copies would leave the frame range"};
        if (auto refusal = candidate.set_drawing_sheet(ref.layer, std::move(sheet)); !refusal.empty()) return refusal;
        selected.push_back({ref.layer, placed.front()});
      }
      std::vector<AnimationKeyEdit> edits;
      for (const auto& ref : keys) {
        auto edit = key_edit(candidate, ref);
        if (!edit) return std::string{"A selected key is unavailable"};
        if (ping_pong) {
          if (edit->frame > double(last - turn)) continue;
          mirror_key(*edit, double(offset - 1));
        } else edit->frame += double(offset);
        edits.push_back(*edit);
      }
      std::vector<TrackKeyRef> created;
      if (!edits.empty() && !candidate.edit_animation_keys(edits, true, &created)) return std::string{"Keys cannot be copied there"};
      selected_keys.insert(selected_keys.end(), created.begin(), created.end());
    }
    editor_.timeline_.timeline_selection.exposures = std::move(selected);
    editor_.timeline_.timeline_selection.keys = std::move(selected_keys);
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::repeat_timeline_selection(std::int32_t count) {
  if (count < 1 || count > 1000) return failure("Repeat 1 to 1000 times");
  return copy_timeline_selection("Repeat", count, false);
}

ActionResult DrawingLayerCommands::ping_pong_timeline_selection() { return copy_timeline_selection("Ping-Pong", 1, true); }

ActionResult DrawingLayerCommands::retime_exposures(std::string label, const std::function<std::int32_t(std::int32_t)>& length) {
  if (editor_.timeline_.timeline_selection.exposures.empty()) return failure("Select exposures first");
  const auto exposures = editor_.timeline_.timeline_selection.exposures;
  return edit_timing(std::move(label), [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    bool valid{};
    std::vector<DrawingExposureRef> resulting;
    for (const auto& [key, entry] : grouped(candidate, exposures, valid)) {
      std::vector<std::int32_t> starts, lengths, mapped;
      for (const auto& exposure : entry.second) {
        starts.push_back(exposure.start);
        lengths.push_back(std::clamp(length(exposure.end - exposure.start), 1, 10000));
      }
      auto sheet = *drawing_sheet_for_edit(candidate, entry.first);
      if (!retime_drawing_exposures(sheet, starts, lengths, &mapped)) return std::string{"Exposures would leave the frame range"};
      if (auto refusal = candidate.set_drawing_sheet(entry.first, std::move(sheet)); !refusal.empty()) return refusal;
      for (const auto start : mapped) resulting.push_back({entry.first, start});
    }
    if (!valid) return std::string{"A selected exposure is unavailable"};
    editor_.timeline_.timeline_selection.exposures = std::move(resulting);
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::retime_selected_exposures(std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Exposure must be 1 to 10000 frames");
  return retime_exposures("Retime Drawings", [&](std::int32_t) { return frames; });
}

ActionResult DrawingLayerCommands::resize_selected_exposures(std::int32_t delta) {
  if (delta == 0) return success();
  return retime_exposures("Hold Length", [&](std::int32_t length) { return length + delta; });
}

ActionResult DrawingLayerCommands::expose_selected_drawings(std::int32_t frames, std::int32_t repeat) {
  if (frames < 1 || frames > 10000 || repeat < 1 || repeat > 1000) return failure("Use 1 to 10000 frames and 1 to 1000 repeats");
  std::vector<std::pair<Uuid, std::vector<Uuid>>> layers;
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto parent = editor_.session_.document.parent_of(id);
    if (!parent || !drawing_sheet_for_edit(editor_.session_.document, *parent)) continue;
    auto found = std::ranges::find(layers, *parent, &std::pair<Uuid, std::vector<Uuid>>::first);
    if (found == layers.end()) found = layers.insert(layers.end(), {*parent, {}});
    found->second.push_back(id);
  }
  if (layers.empty()) return failure("Select drawings of a Drawing Layer in the Object Manager");
  if (std::int64_t(frames) * repeat * std::int64_t(editor_.session_.selection.ordered.size()) > 10000000)
    return failure("The exposures would leave the frame range");
  const auto at = editor_.timeline_.current_frame;
  return edit_timing("Expose Drawings", [&](Document& candidate, const std::vector<Uuid>&, const std::vector<Uuid>&) {
    std::vector<DrawingExposureRef> resulting;
    for (const auto& [layer, drawings] : layers) {
      if (locked(candidate, layer)) return std::string{"The Drawing Layer is locked"};
      auto sheet = *drawing_sheet_for_edit(candidate, layer);
      std::int64_t frame = at;
      for (std::int32_t pass = 0; pass < repeat; ++pass)
        for (const auto& drawing : drawings) {
          if (frame + frames > kDrawingFrameLimit ||
              !assign_drawing_exposure(sheet, std::int32_t(frame), std::int32_t(frame + frames), drawing))
            return std::string{"The exposures would leave the frame range"};
          resulting.push_back({layer, std::int32_t(frame)});
          frame += frames;
        }
      if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return refusal;
    }
    editor_.timeline_.timeline_selection.keys.clear();
    editor_.timeline_.timeline_selection.primary_key.reset();
    editor_.timeline_.timeline_selection.exposures = std::move(resulting);
    return std::string{};
  });
}

}  // namespace vecto::core
