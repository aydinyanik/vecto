#include "vecto/core/automation_editorial.hpp"
#include "vecto/application/exposure_sheet.hpp"
#include "vecto/core/artboard_audio.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/video_time_map.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <unordered_map>

// API-024 (docs/slices/API-024-editorial.md): the desktop's marker, clip timing, Retime Mode, audio output and
// exposure sheet commands over explicit IDs. Retime Mode acts on the selection: the clips become that context for one
// command and the caller's selection is restored, also in the recorded undo step (API-023's pattern).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

std::string lower_extension(const std::filesystem::path& path) {
  auto ext = path.extension().string();
  std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return ext;
}
EditorialMarkerView marker_view(const EditorialMarker& marker, double fps) {
  return {std::string(marker.id.text()), marker.name, marker.color, editorial_frame(marker.start, fps),
          static_cast<std::int32_t>(std::clamp(std::round(marker.duration.seconds() * fps), 0.0, 1000000.0)),
          marker.start.seconds(), marker.duration.seconds()};
}
const ArtboardIntent* find_board(const Document& document, std::string_view id) {
  const auto& boards = document.artboards();
  const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == id; });
  return found == boards.end() ? nullptr : &*found;
}
}  // namespace

Refusal validate_otio_source(const std::filesystem::path& path) {
  const auto bytes = path.u8string();
  if (bytes.empty() || !path.is_absolute() || path != path.lexically_normal() || !path.has_filename())
    return refuse("invalid_path", "Use an absolute, normalized file path");
  if (bytes.size() > kDocumentPathBytes) return refuse("limit_exceeded", "Paths are limited to 4096 bytes");
  if (lower_extension(path) != ".otio") return refuse("unsupported_format", "OpenTimelineIO files end in .otio");
  std::error_code error;
  const auto status = std::filesystem::symlink_status(path, error);
  if (!std::filesystem::exists(status)) return refuse("not_found", "The OTIO file does not exist");
  if (!std::filesystem::is_regular_file(status)) return refuse("invalid_path", "The path names something other than a regular file");
  const auto size = std::filesystem::file_size(path, error);
  if (error || size == 0) return refuse("unsupported_content", "The OTIO file is empty or unreadable");
  if (size > kEditorialOtioBytes) return refuse("limit_exceeded", "OTIO files are limited to 32 MiB");
  return std::nullopt;
}

Refusal validate_otio_destination(const std::filesystem::path& path, bool overwrite) {
  if (lower_extension(path) != ".otio") return refuse("unsupported_format", "OpenTimelineIO files end in .otio");
  return validate_output_destination(path, overwrite);
}

EditorialDescribeResult AutomationCommands::describe_editorial(std::span<const std::string> artboards) const {
  EditorialDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (artboards.size() > kEditorialArtboards) { result.refusal = refuse("limit_exceeded", "Describe at most 16 artboards"); return result; }
  const auto& document = session.document;
  std::vector<const ArtboardIntent*> boards;
  if (artboards.empty()) {
    if (const auto* active = document.find_artboard(session.active_artboard_id)) boards.push_back(active);
  }
  for (const auto& id : artboards) {
    if (const auto* board = find_board(document, id)) boards.push_back(board);
    else result.refused.push_back({id, {}, "not_found"});
  }
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more artboards do not exist"); return result; }
  // Keep indexed view pointers stable while the result vector is populated.
  result.artboards.reserve(boards.size());
  std::unordered_map<std::string_view, EditorialArtboardView*> views;
  for (const auto* board : boards) {
    auto& view = result.artboards.emplace_back();
    view.id = board->id.text(); view.name = board->name; view.active = board->id == session.active_artboard_id;
    view.fps = board->timeline.fps;
    view.playback_start = board->timeline.playback_start; view.playback_end = board->timeline.playback_end;
    if (board->editorial) view.editorial = std::pair{board->editorial->origin.seconds(), board->editorial->duration.seconds()};
    for (const auto& marker : board->markers) {
      if (view.markers.size() == kEditorialDescribedMarkers) { view.truncated = true; break; }
      view.markers.push_back(marker_view(marker, view.fps));
    }
    view.limiter = board->audio_output.limiter; view.ceiling_db = board->audio_output.ceiling_db;
    view.limiter_keyed = document.find_base_animation_track(board->id, std::string(kArtboardAudioLimiter)) != nullptr;
    view.ceiling_keyed = document.find_base_animation_track(board->id, std::string(kArtboardAudioCeiling)) != nullptr;
    views.emplace(board->id.text(), &view);
  }
  for (const auto& image : document.raster.images()) {
    if (!image.video) continue;
    const auto* owner = document.owning_artboard(image.id);
    const auto found = owner ? views.find(owner->id.text()) : views.end();
    if (found == views.end()) continue;
    auto& view = *found->second;
    if (view.clips.size() == kEditorialDescribedClips) { view.truncated = true; continue; }
    const auto& video = *image.video;
    EditorialClipView clip;
    clip.id = image.id.text(); clip.name = image.name; clip.audio = is_editorial_audio(image);
    clip.start = video.start_seconds; clip.source_in = video.source_in; clip.source_out = video_source_out(video);
    clip.end = video_clip_end(document, image); clip.source_duration = video.duration_seconds;
    clip.fps = video.frames_per_second; clip.mode = video.retime.mode; clip.speed = video.retime.speed;
    clip.has_audio = has_audio_stream(image);
    clip.locked = document.effective_lock(image.id, LockScope::full_branch);
    if (video.editorial) {
      clip.editorial = true; clip.missing_reference = video.editorial->missing_reference;
      if (clip.has_audio) { clip.gain = video.editorial->gain; clip.muted = video.editorial->muted; }
      for (const auto& marker : video.editorial->markers) {
        if (clip.markers.size() == 64) break;
        clip.markers.push_back(marker_view(marker, view.fps));
      }
    }
    view.clips.push_back(std::move(clip));
  }
  return result;
}

EditorialEditReceipt AutomationCommands::edit_editorial(const AutomationState& expected, const EditorialEditRequest& request) {
  auto& session = editor_.session_;
  EditorialEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  const auto kind = request.kind;
  const auto history = session.history_revision;

  // The artboard: explicit or active. Markers are native active-artboard commands.
  const ArtboardIntent* board = request.artboard ? find_board(document, *request.artboard)
                                                 : document.find_artboard(session.active_artboard_id);
  const bool board_kind = kind == EditorialEditKind::marker_set || kind == EditorialEditKind::marker_delete ||
                          kind == EditorialEditKind::audio_output || kind == EditorialEditKind::exposure_sheet;
  if (board_kind && !board) return finish(refuse("not_found", "The artboard does not exist"));
  if ((kind == EditorialEditKind::marker_set || kind == EditorialEditKind::marker_delete) &&
      board->id != session.active_artboard_id)
    return finish(refuse("not_applicable", "Markers are edited on the active artboard; activate it first"));

  ActionResult result{true, {}};
  switch (kind) {
    case EditorialEditKind::marker_set: {
      const auto fps = board->timeline.fps;
      EditorialMarker marker;
      if (request.marker) {
        const auto found = std::ranges::find_if(board->markers, [&](const EditorialMarker& m) { return m.id.text() == *request.marker; });
        if (found == board->markers.end()) return finish(refuse("not_found", "No such marker on the artboard"));
        marker = *found;
      } else if (!request.frame) {
        return finish(refuse("invalid_request", "A new marker needs a frame"));
      }
      if (request.frame) marker.start = {static_cast<double>(*request.frame), fps};
      if (request.duration) {
        if (*request.duration < 0) return finish(refuse("out_of_range", "A marker duration is 0 or more frames"));
        marker.duration = {static_cast<double>(*request.duration), fps};
      } else if (!request.marker) {
        marker.duration = {0.0, fps};
      }
      if (request.name) marker.name = *request.name;
      if (request.color) marker.color = *request.color;
      if (!valid_editorial_markers({marker})) return finish(refuse("out_of_range", "The marker's frame, duration, name or colour is out of range"));
      receipt.marker = marker.id.text();
      result = editor_.timeline.set_marker(std::move(marker));
      break;
    }
    case EditorialEditKind::marker_delete: {
      if (!request.marker) return finish(refuse("invalid_request", "Name the marker to delete"));
      const auto found = std::ranges::find_if(board->markers, [&](const EditorialMarker& m) { return m.id.text() == *request.marker; });
      if (found == board->markers.end()) return finish(refuse("not_found", "No such marker on the artboard"));
      receipt.marker = found->id.text();
      result = editor_.timeline.delete_marker(found->id);
      break;
    }
    case EditorialEditKind::clip_timing:
    case EditorialEditKind::retime_mode: {
      std::vector<std::string_view> names;
      if (kind == EditorialEditKind::clip_timing) for (const auto& edit : request.timing) names.push_back(edit.clip);
      else for (const auto& clip : request.clips) names.push_back(clip);
      if (names.empty() || names.size() > kEditorialClipEdits) return finish(refuse("limit_exceeded", "Name 1 to 64 clips"));
      std::unordered_map<std::string_view, const ImageIntent*> images;
      for (const auto& image : document.raster.images()) images.emplace(image.id.text(), &image);
      std::vector<Uuid> ids;
      for (const auto& name : names) {
        const auto found = images.find(name);
        const std::string text(name);
        if (found == images.end()) {
          const bool node = std::ranges::any_of(document.visible_order(), [&](const Uuid& id) { return id.text() == name; });
          receipt.refused.push_back({text, {}, node ? "not_media" : "not_found"});
          continue;
        }
        if (!found->second->video) { receipt.refused.push_back({text, {}, "not_media"}); continue; }
        if (document.effective_lock(found->second->id, LockScope::full_branch)) { receipt.refused.push_back({text, {}, "not_editable"}); continue; }
        if (std::ranges::find(ids, found->second->id) != ids.end()) return finish(refuse("invalid_request", "A clip is listed twice"));
        ids.push_back(found->second->id);
      }
      if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more clips cannot be edited; nothing changed"));
      if (kind == EditorialEditKind::clip_timing) {
        std::vector<ClipTimingEdit> edits;
        for (std::size_t i = 0; i < ids.size(); ++i) {
          const auto& spec = request.timing[i];
          if (!spec.start && !spec.source_in && !spec.source_out) return finish(refuse("invalid_request", "Name start, in or out for every clip"));
          auto timing = *images.at(names[i])->video;
          for (const auto& value : {spec.start, spec.source_in, spec.source_out})
            if (value && !std::isfinite(*value)) return finish(refuse("out_of_range", "Clip times must be finite seconds"));
          if (spec.start) timing.start_seconds = *spec.start;
          if (spec.source_in) timing.source_in = *spec.source_in;
          if (spec.source_out) timing.source_out = *spec.source_out;
          edits.push_back({ids[i], std::move(timing)});
        }
        result = editor_.session.begin_target_transaction("Edit Clips", ids);
        if (result.ok) result = editor_.editorial.stream_clip_timing(edits);
        if (result.ok) result = editor_.session.commit_transaction();
        else if (session.transaction) (void)editor_.session.cancel_transaction();
        break;
      }
      // Retime Mode: no step when every clip already has the mode (the native command refuses that case).
      if (std::ranges::all_of(ids, [&](const Uuid& id) { return document.raster.find_image(id)->video->retime.mode == request.mode; })) break;
      const auto caller = session.selection;
      session.selection.ordered = ids;
      session.selection.primary = ids.front();
      session.selection.range_anchor = session.selection.primary;
      session.selection.view_nodes.clear();
      result = editor_.editorial.set_video_retime_mode(request.mode);
      session.selection = caller;
      if (result.ok && session.history_revision != history && !session.undo.empty()) {
        session.undo.back().before.selection = caller;
        session.undo.back().after.selection = caller;
      }
      break;
    }
    case EditorialEditKind::audio_output: {
      if (request.limiter.has_value() == request.ceiling.has_value())
        return finish(refuse("invalid_request", "Name exactly one of limiter or ceiling"));
      if (request.ceiling && (!std::isfinite(*request.ceiling) || *request.ceiling < kArtboardAudioCeilingMin ||
                              *request.ceiling > kArtboardAudioCeilingMax))
        return finish(refuse("out_of_range", "The ceiling is -24 to 0 dB"));
      const AnimationPropertyAddress address{board->id, std::string(request.limiter ? kArtboardAudioLimiter : kArtboardAudioCeiling)};
      const AnimationValue value = request.limiter ? AnimationValue{*request.limiter} : AnimationValue{*request.ceiling};
      // An explicit frame is the playhead for this command only (keyed edits), as API-022 does.
      const auto original = editor_.timeline_.current_frame;
      if (request.frame && *request.frame != original) result = editor_.timeline.set_current_frame(*request.frame);
      if (result.ok) result = editor_.artboards.edit_audio_output({address}, value);
      if (editor_.timeline_.current_frame != original) (void)editor_.timeline.set_current_frame(original);
      break;
    }
    case EditorialEditKind::exposure_sheet: {
      const auto ext = lower_extension(request.path);
      if (ext != ".csv" && ext != ".xdts") return finish(refuse("unsupported_format", "Exposure sheets end in .csv or .xdts"));
      if (auto refusal = validate_output_destination(request.path, request.overwrite)) return finish(std::move(refusal));
      std::string name = "Untitled";
      if (session.path) { const auto stem = session.path->stem().u8string(); name.assign(stem.begin(), stem.end()); }
      const auto sheet = application::exposure_sheet(document, board->id, name);
      if (sheet.columns.empty()) return finish(refuse("not_applicable", "The artboard has no Drawing Layers to write an exposure sheet for"));
      const auto bytes = ext == ".csv" ? application::exposure_sheet_csv(sheet) : application::exposure_sheet_xdts(sheet);
      std::ofstream output(request.path, std::ios::binary | std::ios::trunc);
      output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      output.close();
      if (!output) return finish(refuse("operation_failed", "The exposure sheet could not be written"));
      receipt.bytes = bytes.size(); receipt.columns = sheet.columns.size();
      receipt.frames = sheet.last >= sheet.first ? static_cast<std::size_t>(sheet.last - sheet.first + 1) : 0;
      receipt.committed = true;
      return finish();
    }
  }
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  const bool recorded = session.history_revision != history;
  receipt.committed = true;
  receipt.history_recorded = recorded;
  if (recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
