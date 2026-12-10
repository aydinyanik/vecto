// Storyboard voice-over (docs/features/storyboard-voice.md): placing generated voice clips and
// keeping them with their shots when the storyboard moves shots.
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/storyboard_voice.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

constexpr std::string_view kVoiceGroupName = "Voice-Over";
constexpr std::size_t kMaximumVoiceClips = 1024;

// The number of shots of `board` linking `clip`.
std::size_t shots_linking(const Document& document, const ArtboardIntent& board, const Uuid& clip) {
  std::size_t count{};
  for (const auto& id : board.children) {
    const auto* group = document.find_group(id);
    if (group && group->composition && group->composition->voice_clip == clip) ++count;
  }
  return count;
}

// The group holding the board's voice clips: the parent of a linked clip, else a new
// "Voice-Over" group at the end of the board.
Uuid voice_group(Document& document, const Uuid& board_id) {
  const auto* board = document.find_artboard(board_id);
  for (const auto& id : board->children) {
    const auto* group = document.find_group(id);
    if (!group || !group->composition || group->composition->voice_clip.text().empty()) continue;
    if (!document.raster.find_image(group->composition->voice_clip)) continue;
    const auto parent = document.parent_of(group->composition->voice_clip);
    if (parent && document.find_group(*parent)) return *parent;
  }
  return document.create_group({board_id, {}, board->children.size()}, {}, std::string(kVoiceGroupName));
}
}  // namespace

ActionResult ArtboardCommands::apply_shot_voices(const Uuid& board_id, const std::vector<ShotVoiceClip>& clips) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before generating voices");
  if (clips.empty()) return {true, {}};
  if (clips.size() > kMaximumVoiceClips) return failure("Generate at most 1024 voices at once");
  const auto before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  if (!candidate.find_artboard(board_id)) return failure("Choose a board");
  for (const auto& voice : clips) {
    const auto* group = candidate.find_group(voice.shot);
    const auto owner = candidate.owning_artboard(voice.shot);
    if (!group || !group->composition || !owner || owner->id != board_id)
      return failure("Each voice belongs to a shot of this board");
    if (!voice.clip || !is_editorial_audio(*voice.clip) || !valid_image(*voice.clip) ||
        !std::isfinite(voice.start_seconds) || voice.source.size() > kMaximumShotVoiceSource)
      return failure("A generated voice clip was rejected");
    if (candidate.effective_lock(voice.shot, LockScope::full_branch)) return failure("Unlock the shot first");

    // Replace the previous clip where it is, unless another shot links it too.
    const auto previous = group->composition->voice_clip;
    std::optional<HierarchyTarget> target;
    if (!previous.text().empty() && candidate.raster.find_image(previous) &&
        shots_linking(candidate, *candidate.find_artboard(board_id), previous) == 1) {
      if (candidate.effective_lock(previous, LockScope::full_branch)) return failure("Unlock the shot's voice clip first");
      auto parent = candidate.parent_of(previous);
      if (parent && !candidate.find_group(*parent)) parent.reset();
      const auto& siblings = parent ? candidate.find_group(*parent)->children : candidate.find_artboard(board_id)->children;
      const auto index = std::size_t(std::ranges::find(siblings, previous) - siblings.begin());
      target = HierarchyTarget{board_id, parent, index};
      if (!candidate.erase_nodes({previous})) return failure("The shot's previous voice clip cannot be removed");
    }
    if (!target) {
      const auto group_id = voice_group(candidate, board_id);
      if (group_id.text().empty()) return failure("The Voice-Over group cannot be created");
      target = HierarchyTarget{board_id, group_id, candidate.find_group(group_id)->children.size()};
    }

    auto clip = *voice.clip;
    clip.video->start_seconds = voice.start_seconds;
    clip.name = "Voice: " + group->name;
    const auto clip_id = candidate.raster.create_image(*target, std::move(clip));
    if (clip_id.text().empty()) return failure("The voice clip cannot be placed");

    auto shot = *candidate.find_group(voice.shot);
    shot.composition->voice_clip = clip_id;
    shot.composition->voice_source = voice.source;
    if (!candidate.replace_group(voice.shot, std::move(shot))) return failure("The shot's voice link was rejected");
  }
  if (!candidate.finite()) return failure("The voice clips were rejected");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Generate Voice", before);
  return {true, {}};
}

ActionResult ArtboardCommands::follow_voice_clips(const Document& before) {
  auto& document = editor_.session_.document;
  std::vector<std::pair<Uuid, double>> moves;
  for (const auto& artboard : document.artboards()) {
    for (const auto& id : artboard.children) {
      const auto* group = document.find_group(id);
      const auto* earlier = before.find_group(id);
      if (!group || !group->composition || !earlier || !earlier->composition) continue;
      const auto& clip_id = group->composition->voice_clip;
      if (clip_id.text().empty() || clip_id != earlier->composition->voice_clip) continue;
      const double change = group->composition->in_seconds - earlier->composition->in_seconds;
      const auto* clip = document.raster.find_image(clip_id);
      if (std::abs(change) < 1e-9 || !clip || !clip->video) continue;
      // A shared clip follows its first shot only.
      if (std::ranges::any_of(moves, [&](const auto& move) { return move.first == clip_id; })) continue;
      moves.emplace_back(clip_id, clip->video->start_seconds + change);
    }
  }
  for (const auto& [clip, start] : moves) {
    if (document.effective_lock(clip, LockScope::full_branch)) continue;
    if (const auto result = editor_.apply_edits({{"video.start", start}}, {clip}); !result.ok) return result;
  }
  return {true, {}};
}
}  // namespace vecto::core
