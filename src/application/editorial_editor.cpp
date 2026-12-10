#include "vecto/core/video_time_map.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "recording_import.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace vecto::core {
PreparedEditorialImport prepare_editorial_import(const Document& document, const Uuid& active_artboard,
                                                 const EditorialImport& source, std::stop_token stop) {
  const auto check_cancelled = [&] { if (stop.stop_requested()) throw std::runtime_error("Cancelled"); };
  check_cancelled();
  Document candidate = document;
  std::size_t count{}; Uuid first_clip;
  std::function<Uuid(const EditorialImport&, unsigned)> prepare = [&](const EditorialImport& source, unsigned depth) {
  if (depth > 16 || !valid_editorial(source.intent) || source.tracks.size() > 1024 ||
      source.intent.origin.rate < 1 || source.intent.origin.rate > 240)
    throw std::runtime_error("Invalid editorial sequence, nesting depth or sequence rate");
  const auto id = make_uuid_v7();
  if (!candidate.create_artboard_after(active_artboard, id, source.name.empty() ? "Editorial" : source.name))
    throw std::runtime_error("Unable to create editorial artboard");
  auto board = *candidate.find_artboard(id);
  board.width = source.width; board.height = source.height; board.transparent_background = true;
  board.editorial = source.intent; board.timeline.fps = source.intent.origin.rate;
  board.markers = std::exchange(board.editorial->markers, {});
  shift_editorial_markers(board.markers, source.intent.origin.seconds());
  const auto start = source.intent.origin.value;
  const auto end = start + source.intent.duration.seconds() * board.timeline.fps;
  if (std::abs(start) > 1000000 || std::abs(end) > 1000000) throw std::runtime_error("Editorial range exceeds the timeline limit");
  board.timeline.playback_start = static_cast<std::int32_t>(std::floor(start));
  board.timeline.playback_end = static_cast<std::int32_t>(std::max(std::floor(start), std::ceil(end) - 1));
  if (!candidate.replace_artboard(board) || !candidate.finite()) throw std::runtime_error("Invalid editorial artboard");
  // Native hierarchy is front-to-back; OTIO stacks are bottom-to-top.
  for (auto t = source.tracks.rbegin(); t != source.tracks.rend(); ++t) {
    check_cancelled();
    if (!valid_editorial(t->intent)) throw std::runtime_error("Invalid editorial track");
    const auto track = candidate.create_group({id, {}, candidate.find_artboard(id)->children.size()}, {},
        t->name.empty() ? (t->intent.audio ? "Audio" : "Video") : t->name);
    if (track.text().empty()) throw std::runtime_error("Unable to create editorial track");
    auto group = *candidate.find_group(track); group.editorial = t->intent;
    group.visibility = t->enabled ? Visibility::inherit : Visibility::off;
    if (!candidate.replace_group(track, group)) throw std::runtime_error("Invalid editorial track");
    for (const auto& clip : t->clips) {
      check_cancelled();
      if (++count > 10000 || !clip.video || !valid_image(clip)) throw std::runtime_error("Invalid editorial clip");
      auto positioned = clip;
      positioned.transform.position = {board.width * .5, board.height * .5};
      const auto clip_id = candidate.raster.create_image({id, track, candidate.find_group(track)->children.size()}, positioned);
      if (clip_id.text().empty() || import_recording_artwork(candidate, clip_id).text().empty())
        throw std::runtime_error("Unable to create editorial clip");
      if (depth == 0 && first_clip.text().empty()) first_clip = clip_id;
    }
    for (const auto& nested : t->compositions) {
      check_cancelled();
      if (++count > 10000 || !nested.source) throw std::runtime_error("Invalid nested editorial composition");
      const auto source_id = prepare(*nested.source, depth + 1);
      const auto placement = candidate.create_group({id, track, candidate.find_group(track)->children.size()}, {}, nested.name);
      if (placement.text().empty()) throw std::runtime_error("Unable to create Artboard Instance");
      auto value = *candidate.find_group(placement); value.composition = nested.timing; value.composition->source = source_id;
      value.blend_mode = BlendMode::normal; value.visibility = nested.enabled ? Visibility::inherit : Visibility::off;
      if (!candidate.replace_group(placement, value)) throw std::runtime_error("Invalid nested editorial timing");
      if (depth == 0 && first_clip.text().empty()) first_clip = placement;
    }
  }
  return id;
  };
  const auto id = prepare(source, 0);
  check_cancelled();
  if (!candidate.finite()) throw std::runtime_error("Invalid editorial document");
  return {std::move(candidate), id, first_clip, active_artboard, document.mutation_revision()};
}

ActionResult EditorialCommands::import_editorial(PreparedEditorialImport prepared) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before importing OTIO"};
  if (prepared.document.id() != editor_.session_.document.id() || prepared.base_revision != editor_.session_.document.mutation_revision() ||
      prepared.base_artboard != editor_.session_.active_artboard_id)
    return {false, "Document changed during OTIO preparation; import again"};
  const auto* board = prepared.document.find_artboard(prepared.artboard);
  if (!board || !board->editorial || editor_.session_.document.find_artboard(prepared.artboard) ||
      (!prepared.first_clip.text().empty() && !prepared.document.contains_node(prepared.first_clip)))
    return {false, "Invalid prepared editorial document"};
  try {
    const auto start = board->timeline.playback_start;
    SelectionState next;
    if (!prepared.first_clip.text().empty()) { next.ordered.push_back(prepared.first_clip); next.primary = prepared.first_clip; }
    const auto before = editor_.snapshot();
    editor_.session_.document = std::move(prepared.document); editor_.session_.active_artboard_id = prepared.artboard; editor_.session_.selection = std::move(next);
    editor_.session_.active_artboard_index_hint = std::size_t(std::ranges::find(editor_.session_.document.artboards(), editor_.session_.active_artboard_id, &ArtboardIntent::id) - editor_.session_.document.artboards().begin());
    editor_.timeline_.current_frame = start;
    editor_.evaluate(); editor_.push_history("Import OpenTimelineIO", before);
    return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}

ActionResult EditorialCommands::stream_clip_timing(const std::vector<ClipTimingEdit>& edits) {
  if (!editor_.session_.transaction || edits.empty()) return {false, "Clip editing requires an active transaction"};
  Document candidate = editor_.session_.document;
  std::set<std::string> seen;
  for (const auto& edit : edits) {
    const auto* image = candidate.raster.find_image(edit.id);
    if (!image || !image->video || !seen.insert(edit.id.text()).second ||
        std::ranges::find(editor_.session_.transaction->captured_targets, edit.id) == editor_.session_.transaction->captured_targets.end() ||
        candidate.effective_lock(edit.id, LockScope::full_branch)) return {false, "Clip is unavailable or locked"};
    auto replacement = *image;
    // Metadata, decoder identities and source duration are not timing edits.
    replacement.video->start_seconds = edit.timing.start_seconds;
    replacement.video->source_in = edit.timing.source_in;
    replacement.video->source_out = edit.timing.source_out;
    if (!candidate.raster.replace_image(edit.id, replacement)) return {false, "Trim exceeds the available source range"};
  }
  editor_.session_.transaction->position_feedback_excluded = true;
  editor_.session_.document = std::move(candidate); editor_.evaluate();
  return {true, {}};
}
ActionResult EditorialCommands::set_video_retime_mode(VideoRetimeMode mode) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return {false, "Finish the current edit first"};
  auto candidate = editor_.session_.document; bool changed{};
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* image = candidate.raster.find_image(id);
    if (!image || !image->video || image->video->retime.mode == mode) continue;
    if (candidate.effective_lock(id, LockScope::full_branch)) return {false, "Video clip is locked"};
    auto copy = *image;
    copy.video->retime.mode = mode;
    if (mode == VideoRetimeMode::remap) copy.video->retime.source_time = copy.video->source_in;
    if (!candidate.raster.replace_image(id, copy)) return {false, "Retime mode change failed"};
    changed = true;
    if (mode != VideoRetimeMode::remap || candidate.find_base_animation_track(id, "retime.source_time")) continue;
    // Identity mapping (AE-style): Source In at the clip start, Source Out at its end.
    const auto* board = candidate.owning_artboard(id);
    const double fps = board ? board->timeline.fps : candidate.timeline().fps;
    const auto& video = *copy.video;
    if (!candidate.upsert_animation_key(id, "retime.source_time", video.start_seconds * fps, video.source_in,
            AnimationInterpolation::linear) ||
        !candidate.upsert_animation_key(id, "retime.source_time", video_clip_end(candidate, copy) * fps,
            video_source_out(video), AnimationInterpolation::linear))
      return {false, "Cannot create the Time Remap curve"};
  }
  if (!changed) return {false, "Select a video clip with a different Retime Mode"};
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate); editor_.evaluate(); editor_.push_history("Change Retime Mode", before);
  return {true, {}};
}
} // namespace vecto::core
