// Storyboard shots (docs/features/painting-and-animation.md Stage 12b).
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/composition_time.hpp"
#include "vecto/core/editor_core.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

double length_of(const ArtboardCompositionIntent& timing) { return std::max(0.0, timing.out_seconds - timing.in_seconds); }

constexpr std::size_t kMaximumAddedShots = 256;
constexpr std::size_t kMaximumShotName = 256;  // bytes
constexpr double kMaximumShotSeconds = 1000000;
constexpr double kNewShotSeconds = 3.0;
}  // namespace

std::vector<Uuid> ArtboardCommands::storyboard_shots(const Uuid& board) const {
  std::vector<Uuid> shots;
  const auto& document = editor_.session_.document;
  const auto* artboard = document.find_artboard(board);
  if (!artboard) return shots;
  for (const auto& id : artboard->children)
    if (const auto* group = document.find_group(id); group && group->composition) shots.push_back(id);
  std::ranges::stable_sort(shots, {}, [&](const Uuid& id) { return document.find_group(id)->composition->in_seconds; });
  return shots;
}

ActionResult ArtboardCommands::reorder_shots(const Uuid& board, const std::vector<Uuid>& order) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before reordering shots");
  const auto shots = storyboard_shots(board);
  if (order.size() != shots.size() || !std::ranges::all_of(shots, [&](const Uuid& id) { return std::ranges::count(order, id) == 1; }))
    return failure("Reorder every shot of the board once");
  const auto& document = editor_.session_.document;
  double start = order.empty() ? 0 : document.find_group(order.front())->composition->in_seconds;
  for (const auto& id : order) start = std::min(start, document.find_group(id)->composition->in_seconds);
  const auto before = editor_.snapshot();
  if (const auto result = lay_out_shots(order, start); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  if (const auto result = follow_voice_clips(before.document); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  if (editor_.session_.document == before.document) return {true, {}};
  editor_.evaluate();
  editor_.push_history("Reorder Shots", before);
  return {true, {}};
}

ActionResult ArtboardCommands::apply_shot_edit(const Uuid& shot, const ShotEdit& edit) {
  const auto* group = editor_.session_.document.find_group(shot);
  const auto* board = editor_.session_.document.owning_artboard(shot);
  if (!group || !group->composition || !board) return failure("Select a shot");
  if (editor_.session_.document.effective_lock(shot, LockScope::full_branch)) return failure("Unlock the shot first");
  // The document is replaced below: keep the board's ID, not a pointer into it.
  const Uuid board_id = board->id;
  if (edit.name) {
    const bool blank = std::ranges::all_of(*edit.name, [](unsigned char c) { return std::isspace(c) != 0; });
    if (blank || edit.name->size() > kMaximumShotName) return failure("A shot name is 1 to 256 characters");
  }
  if ((edit.action && edit.action->size() > kMaximumShotText) ||
      (edit.dialogue && edit.dialogue->size() > kMaximumShotText))
    return failure("Shot action and dialogue are limited to 4096 characters each");
  if (edit.details && !valid_shot_details(*edit.details)) return failure("Choose listed shot details");
  if (edit.voice && !valid_shot_voice(*edit.voice)) return failure("Choose a listed voice");
  if (edit.length_seconds &&
      (!std::isfinite(*edit.length_seconds) || *edit.length_seconds <= 0 || *edit.length_seconds > kMaximumShotSeconds))
    return failure("A shot lasts more than zero seconds");
  if (edit.start_seconds && (!std::isfinite(*edit.start_seconds) || std::abs(*edit.start_seconds) > kMaximumShotSeconds))
    return failure("Choose a start within the timeline");

  // The caller (edit_shots) restores the document when this fails part way.
  const auto timing_of = [&](const Uuid& id) { return *editor_.session_.document.find_group(id)->composition; };
  const auto move_interval = [&](const Uuid& id, double in, double out) {
    return editor_.apply_edits({{"composition.in", in}, {"composition.out", out}}, {id});
  };

  // Name, text and details: one candidate document.
  if (edit.name || edit.action || edit.dialogue || edit.details || edit.voice) {
    auto candidate = editor_.session_.document;
    if (edit.name && *edit.name != group->name) {
      std::string error;
      if (!candidate.rename_node(shot, *edit.name, &error))
        return failure(error.empty() ? "The shot name was rejected" : error);
    }
    auto value = *candidate.find_group(shot);
    if (edit.action) value.composition->action = *edit.action;
    if (edit.dialogue) value.composition->dialogue = *edit.dialogue;
    if (edit.details) value.composition->details = *edit.details;
    if (edit.voice) value.composition->voice = *edit.voice;
    const bool described = value.composition != candidate.find_group(shot)->composition;
    if (described && !candidate.replace_group(shot, std::move(value))) return failure("The shot details were rejected");
    if (!(candidate == editor_.session_.document)) editor_.session_.document = std::move(candidate);
  }

  if (edit.start_seconds) {
    const auto shots = storyboard_shots(board_id);
    const auto index = std::size_t(std::ranges::find(shots, shot) - shots.begin());
    if (index == shots.size()) return failure("Only a board's top-level shots have a start");
    const auto timing = timing_of(shot);
    const double start = *edit.start_seconds;
    const double change = start - timing.in_seconds;
    if (std::abs(change) < 1e-9) {
      // Already there.
    } else if (index == 0) {
      // The first shot has no cut before it: the shot moves and every later shot
      // ripples by the same change, keeping the board's shots end to end. Whole
      // intervals move, so each shot keeps its content (source time counts from Parent In).
      // Moving later goes from the last shot back; moving earlier goes from the first on.
      for (std::size_t i = 0; i < shots.size(); ++i) {
        const auto& id = shots[change > 0 ? shots.size() - 1 - i : i];
        const auto other = timing_of(id);
        if (const auto result = move_interval(id, other.in_seconds + change, other.out_seconds + change); !result.ok)
          return result;
      }
    } else {
      // Roll the cut: the shot before ends at the new start and this shot begins there.
      // Like trimming Parent In on the timeline, this shot's source offset follows the
      // change so every frame it still covers shows the same source time.
      const auto& previous = shots[index - 1];
      const auto earlier = timing_of(previous);
      if (start <= earlier.in_seconds + 1e-9 || start >= timing.out_seconds - 1e-9)
        return failure("Both shots at the cut must last more than zero seconds");
      const double offset = timing.source_offset_seconds +
          composition_elapsed_seconds(editor_.session_.document, shot, timing.in_seconds, start, timing.speed);
      if (!std::isfinite(offset)) return failure("The shot's speed cannot be followed to the new start");
      auto result = editor_.apply_edits({{"composition.out", start}}, {previous});
      if (result.ok)
        result = editor_.apply_edits({{"composition.in", start}, {"composition.offset", offset}}, {shot});
      if (!result.ok) return result;
    }
  }

  if (edit.length_seconds) {
    const auto timing = timing_of(shot);
    const double seconds = *edit.length_seconds;
    const double change = timing.in_seconds + seconds - timing.out_seconds;
    if (std::abs(change) >= 1e-9) {
      // Later shots (starting at or after this one's end) ripple by the change.
      std::vector<std::pair<Uuid, ArtboardCompositionIntent>> moved;
      for (const auto& id : storyboard_shots(board_id))
        if (id != shot)
          if (const auto other = timing_of(id); other.in_seconds >= timing.out_seconds - 1e-9)
            moved.emplace_back(id, other);
      // Growing moves the later shots out of the way first; shrinking moves them back after.
      auto result = change > 0 ? ActionResult{true, {}} : move_interval(shot, timing.in_seconds, timing.in_seconds + seconds);
      for (auto it = moved.begin(); result.ok && it != moved.end(); ++it)
        result = move_interval(it->first, it->second.in_seconds + change, it->second.out_seconds + change);
      if (result.ok && change > 0) result = move_interval(shot, timing.in_seconds, timing.in_seconds + seconds);
      if (!result.ok) return result;
    }
  }

  return {true, {}};
}

ActionResult ArtboardCommands::edit_shot(const Uuid& shot, const ShotEdit& edit) {
  return edit_shots({{shot, edit}});
}

ActionResult ArtboardCommands::edit_shots(const std::vector<std::pair<Uuid, ShotEdit>>& edits) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before changing the shot");
  if (edits.empty()) return {true, {}};
  const auto before = editor_.snapshot();
  for (const auto& [shot, edit] : edits) {
    if (const auto result = apply_shot_edit(shot, edit); !result.ok) {
      editor_.restore(before);
      editor_.evaluate();
      return result;
    }
  }
  if (const auto result = follow_voice_clips(before.document); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  if (editor_.session_.document == before.document) return {true, {}};
  editor_.evaluate();
  editor_.push_history(edits.size() == 1 ? "Edit Shot" : "Edit Shots", before);
  return {true, {}};
}

ActionResult ArtboardCommands::lay_out_shots(const std::vector<Uuid>& order, double start) {
  const auto& document = editor_.session_.document;
  std::vector<std::pair<Uuid, std::pair<double, double>>> placed;
  for (const auto& id : order) {
    const auto length = length_of(*document.find_group(id)->composition);
    placed.push_back({id, {start, start + length}});
    start += length;
  }
  for (const auto& [id, span] : placed) {
    const auto* timing = &*editor_.session_.document.find_group(id)->composition;
    if (std::abs(timing->in_seconds - span.first) < 1e-9 && std::abs(timing->out_seconds - span.second) < 1e-9) continue;
    // Moving the whole interval keeps the shot's content: source time counts from Parent In.
    if (const auto result = editor_.apply_edits({{"composition.in", span.first}, {"composition.out", span.second}}, {id});
        !result.ok)
      return result;
  }
  return {true, {}};
}

ActionResult ArtboardCommands::insert_shots(const Uuid& board, const std::vector<Uuid>& sources, std::size_t index) {
  auto candidate = editor_.session_.document;
  if (!candidate.find_artboard(board)) return failure("Choose a board");
  if (sources.empty()) return failure("Choose at least one artboard");
  if (sources.size() > kMaximumAddedShots) return failure("Add at most 256 shots at once");
  for (const auto& source : sources) {
    if (!candidate.find_artboard(source)) return failure("Choose existing artboards as shots");
    if (source == board) return failure("A board cannot be one of its own shots");
  }
  auto order = storyboard_shots(board);
  const auto& clock = candidate.timeline(board);
  double start = clock.playback_start / clock.fps;
  if (!order.empty()) {
    start = candidate.find_group(order.front())->composition->in_seconds;
    for (const auto& id : order) start = std::min(start, candidate.find_group(id)->composition->in_seconds);
  }
  double end = start;
  for (const auto& id : order) end = std::max(end, candidate.find_group(id)->composition->out_seconds);
  std::vector<Uuid> added;
  for (const auto& source : sources) {
    const auto position = candidate.find_artboard(board)->children.size();
    const auto id = candidate.create_group({board, std::nullopt, position}, {}, candidate.find_artboard(source)->name);
    const auto* group = candidate.find_group(id);
    if (!group) return failure("The board cannot accept shots");
    const auto& from = candidate.timeline(source);
    ArtboardCompositionIntent timing;
    timing.source = source;
    timing.source_offset_seconds = from.playback_start / from.fps;
    timing.in_seconds = end;
    timing.out_seconds = end + (double(from.playback_end) - from.playback_start + 1) / from.fps;
    end = timing.out_seconds;
    auto value = *group;
    value.composition = timing;
    value.blend_mode = BlendMode::normal;
    if (!candidate.replace_group(id, std::move(value)))
      return failure("That shot would create a composition dependency cycle");
    added.push_back(id);
  }
  if (!candidate.finite()) return failure("The shots would leave an invalid dependency");
  order.insert(order.begin() + std::ptrdiff_t(std::min(index, order.size())), added.begin(), added.end());
  editor_.session_.document = std::move(candidate);
  if (const auto result = lay_out_shots(order, start); !result.ok) return result;
  editor_.session_.selection.ordered = added;
  editor_.session_.selection.primary = added.front();
  editor_.session_.selection.range_anchor = added.front();
  return {true, {}};
}

ActionResult ArtboardCommands::add_shots(const Uuid& board, const std::vector<Uuid>& sources, std::size_t index) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before adding shots");
  const auto before = editor_.snapshot();
  if (const auto result = insert_shots(board, sources, index); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  if (const auto result = follow_voice_clips(before.document); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  editor_.evaluate();
  editor_.push_history(sources.size() == 1 ? "Add Shot" : "Add Shots", before);
  return {true, {}};
}

ActionResult ArtboardCommands::new_shot(const Uuid& board, std::size_t index, Uuid artboard) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before adding a shot");
  if (!editor_.session_.document.find_artboard(board)) return failure("Choose a board");
  const auto shots = storyboard_shots(board);
  index = std::min(index, shots.size());
  // The new shot follows the one before it: its settings, size and length.
  Uuid after = board;
  double seconds = kNewShotSeconds;
  if (!shots.empty()) {
    const auto& previous = *editor_.session_.document.find_group(shots[index > 0 ? index - 1 : 0])->composition;
    seconds = length_of(previous);
    if (editor_.session_.document.find_artboard(previous.source)) after = previous.source;
  }
  const auto before = editor_.snapshot();
  auto& document = editor_.session_.document;
  const auto restore = [&](ActionResult result) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  };
  if (!document.create_artboard_after(after, artboard, "Shot " + std::to_string(shots.size() + 1)))
    return restore(failure("Shot creation requires a unique UUIDv7"));
  const double fps = document.timeline(artboard).fps;
  const auto frames = std::max<std::int32_t>(1, std::int32_t(std::lround(seconds * fps)));
  if (!document.set_artboard_timeline(artboard, fps, 0, frames - 1)) return restore(failure("The shot length was rejected"));
  if (const auto result = insert_shots(board, {artboard}, index); !result.ok) return restore(result);
  if (const auto result = follow_voice_clips(before.document); !result.ok) return restore(result);
  editor_.evaluate();
  editor_.push_history("New Shot", before);
  return {true, {}};
}

}  // namespace vecto::core
