// GAME-007: Vecto's reference for the conformance harness and the export report's last
// line. The reference comes from Vecto's own evaluation, never from the exported data:
// the rest copy of the captured document plays one Action at a time as its only animation
// (the source's tracks as timeline keys, shifted so timeline frame = Action frame), the
// output evaluator samples it (bone stretch, constraints and every other evaluation stage
// included) and the evaluated document gives each node's and cutout's world matrix.
#include "vecto/application/game_character_conformance.hpp"

#include "vecto/application/game_character_mesh.hpp"  // GAME-010
#include "vecto/application/game_character_live_mesh.hpp"  // GAME-011
#include "vecto/application/game_character_in_front.hpp"  // GAME-012
#include "vecto/application/game_character_sequence.hpp"  // GAME-033
#include "vecto/application/game_character_draw_order.hpp"  // GAME-035
#include "vecto/application/output.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto_runtime/character.hpp"
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <tuple>  // GAME-030

namespace vecto::application {
namespace {

using core::AffineTransform;
using core::Point;
using Reference = vecto_runtime::tools::Reference;
using ReferencePose = vecto_runtime::tools::ReferencePose;

AffineTransform translation(Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

AffineTransform world_of(const core::Document& document, const core::Uuid& id) {
  const auto world = document.world_matrix(id);
  if (!world) throw std::runtime_error("The conformance check cannot place ‘" + std::string(document.name_of(id)) + "’.");
  return *world;
}

class ReferenceBuilder final {
 public:
  ReferenceBuilder(GameCharacterSnapshot& snapshot, const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                   std::stop_token stop)
      : snapshot_(snapshot), plan_(plan), atlas_(atlas), stop_(std::move(stop)) {}

  Reference run() {
    Reference reference;
    reference.character = plan_.name;
    for (const auto& node : plan_.nodes) reference.nodes.push_back(node.id.text());
    for (const auto index : atlas_.draw_order) reference.slots.push_back(plan_.parts[index].id.text());
    add_game_character_mesh_slots(plan_, atlas_, reference);  // GAME-010
    add_game_character_sequence_slots(plan_, atlas_, reference);  // GAME-033
    // Rest: the captured document without animation, evaluated once.
    // GAME-020: cutouts are measured in the forward-kinematics rest pose the atlas renders, before
    // the rest pose itself is evaluated (evaluate() keeps the last scene for GAME-010's outlines).
    auto unconstrained = snapshot_.rest;
    const bool constrained = disable_game_character_constraints(unconstrained.document);
    if (constrained) measure_rest(evaluate(unconstrained, 0, nullptr));
    auto rest = snapshot_.rest;
    const auto rest_document = evaluate(rest, 0, nullptr);
    if (!constrained) measure_rest(rest_document);
    if (snapshot_.scene_sink) snapshot_.scene_sink({}, 0, scene_, character_);  // GAME-041: the Game Preview
    reference.poses.push_back(pose_of(rest_document, {}, 0));
    // GAME-032: each Skin's picture, and None's: the rest pose with Active Skin set to it.
    if (!plan_.skins.skins.empty()) {
      std::vector<std::pair<core::Uuid, std::string>> shown{{core::Uuid{}, std::string()}};
      for (const auto& skin : plan_.skins.skins) shown.emplace_back(skin.id, skin.name);
      for (const auto& [id, name] : shown) {
        auto dressed = snapshot_.rest;
        (void)dressed.document.characters.set_active_skin(plan_.root, id);
        auto pose = pose_of(evaluate(dressed, 0, nullptr), {}, 0);
        pose.skin = name;
        reference.poses.push_back(std::move(pose));
      }
    }
    for (const auto& action : plan_.actions) add_action(reference, action);
    return reference;
  }

  // GAME-030: the rest pose and the crossfade of two Actions placed as overlapping clips.
  Reference run_crossfade(std::string_view from, std::string_view to, double to_start) {
    Reference reference;
    reference.character = plan_.name;
    for (const auto& node : plan_.nodes) reference.nodes.push_back(node.id.text());
    for (const auto index : atlas_.draw_order) reference.slots.push_back(plan_.parts[index].id.text());
    // GAME-020: cutouts are measured in the forward-kinematics rest pose the atlas renders, before
    // the rest pose itself is evaluated (evaluate() keeps the last scene for GAME-010's outlines).
    auto unconstrained = snapshot_.rest;
    const bool constrained = disable_game_character_constraints(unconstrained.document);
    if (constrained) measure_rest(evaluate(unconstrained, 0, nullptr));
    // GAME-012 integration fix: mesh slots, as run() lists them (pose_of writes their rows).
    add_game_character_mesh_slots(plan_, atlas_, reference);
    add_game_character_sequence_slots(plan_, atlas_, reference);  // GAME-033
    auto rest = snapshot_.rest;
    const auto rest_document = evaluate(rest, 0, nullptr);
    if (!constrained) measure_rest(rest_document);
    reference.poses.push_back(pose_of(rest_document, {}, 0));
    add_crossfade(reference, action_named(from), action_named(to), to_start);
    return reference;
  }

  // GAME-042: the rest pose and the Game Preview's blend, `to` queued after `from`'s first cycle.
  Reference run_queue(std::string_view from, std::string_view to, double mix) {
    Reference reference;
    reference.character = plan_.name;
    for (const auto& node : plan_.nodes) reference.nodes.push_back(node.id.text());
    for (const auto index : atlas_.draw_order) reference.slots.push_back(plan_.parts[index].id.text());
    auto unconstrained = snapshot_.rest;
    const bool constrained = disable_game_character_constraints(unconstrained.document);
    if (constrained) measure_rest(evaluate(unconstrained, 0, nullptr));
    add_game_character_mesh_slots(plan_, atlas_, reference);
    add_game_character_sequence_slots(plan_, atlas_, reference);
    auto rest = snapshot_.rest;
    const auto rest_document = evaluate(rest, 0, nullptr);
    if (!constrained) measure_rest(rest_document);
    reference.poses.push_back(pose_of(rest_document, {}, 0));
    add_queue(reference, action_named(from), action_named(to), mix);
    return reference;
  }

 private:
  core::Document evaluate(OutputSnapshot& shot, std::int64_t frame, OutputEvaluation* reuse) {
    if (stop_.stop_requested()) throw std::runtime_error("Export cancelled");
    shot.frame = frame;
    core::Document sampled;
    // GAME-010: the scene is kept for the outlines Vecto draws for mesh slots.
    scene_ = evaluate_output(shot, stop_, {}, &sampled, core::EvaluationQuality::final, reuse, reuse ? &shot : nullptr);
    return sampled;
  }

  // Character space (format.md section 2): the root's runtime frame without its rotation and
  // scale, as the atlas measures the rest bounds. Rest corners: each cutout's trimmed image
  // rectangle in document world space.
  void measure_rest(const core::Document& document) {
    const auto& root = plan_.nodes.front();
    core::TransformIntent turn;
    turn.rotation = root.rotation;
    turn.scale = {root.scale_x, root.scale_y};
    const auto root_frame = core::compose(world_of(document, root.id), translation(root.origin));
    const auto inverse_turn = core::inverse(core::affine_from(turn));
    const auto to_character = inverse_turn ? core::inverse(core::compose(root_frame, *inverse_turn)) : std::nullopt;
    if (!to_character) throw std::runtime_error("The Game Character has a scale of zero at rest.");
    character_ = *to_character;
    const double scale = core::game_character_page_scale(plan_.settings);  // GAME-044: the main Size
    for (const auto index : atlas_.draw_order) {
      if (game_character_sequence_atlas_of(atlas_, index)) {
        rest_corners_.emplace_back();  // GAME-033: measured per cel below
        continue;
      }
      const auto& part = plan_.parts[index];
      const auto found = std::ranges::find(atlas_.regions, index, &GameCharacterRegion::part);
      if (found == atlas_.regions.end()) throw std::runtime_error("A cutout of the atlas has no region.");
      const auto& node = plan_.nodes[part.node];
      const auto frame = core::compose(world_of(document, node.id), translation(node.origin));
      const auto center = core::transform_point(frame, {found->center_x, found->center_y});
      const double left = center.x - found->width_units / 2 + found->offset_x / scale;
      const double top = center.y - found->height_units / 2 + found->offset_y / scale;
      const double right = left + found->width / scale;
      const double bottom = top + found->height / scale;
      Corners corners;
      corners.points = {Point{left, top}, Point{left, bottom}, Point{right, bottom}, Point{right, top}};
      const auto from_rest = core::inverse(world_of(document, part.id));
      if (!from_rest) throw std::runtime_error("A cutout has a scale of zero at rest.");
      corners.from_rest = *from_rest;
      rest_corners_.push_back(corners);
    }
    sequence_rest_ = measure_game_character_sequences(document, plan_, atlas_);  // GAME-033
  }

  ReferencePose pose_of(const core::Document& document, const std::string& action, double frame) const {
    ReferencePose pose;
    pose.action = action;
    pose.frame = frame;
    for (const auto& node : plan_.nodes) {
      const auto m = core::compose(character_, core::compose(world_of(document, node.id), translation(node.origin)));
      pose.world.push_back({m.a, m.b, m.c, m.d, m.tx, m.ty});
    }
    for (std::size_t slot = 0; slot < atlas_.draw_order.size(); ++slot) {
      if (game_character_sequence_atlas_of(atlas_, atlas_.draw_order[slot])) {
        // GAME-033: the quad of the cel Vecto draws.
        pose.corners.push_back(game_character_sequence_corners(document, scene_, plan_, sequence_rest_,
                                                               atlas_.draw_order[slot], character_));
        continue;
      }
      const auto& part = plan_.parts[atlas_.draw_order[slot]];
      // GAME-022: a part a pose hides is not drawn (its row is null).
      if (game_character_hidden(scene_, document, part.id)) {
        pose.corners.emplace_back();
        continue;
      }
      const auto& rest = rest_corners_[slot];
      const auto moved = core::compose(character_, core::compose(world_of(document, part.id), rest.from_rest));
      std::array<double, 8> row{};
      for (std::size_t corner = 0; corner < 4; ++corner) {
        const auto p = core::transform_point(moved, rest.points[corner]);
        row[corner * 2] = p.x;
        row[corner * 2 + 1] = p.y;
      }
      pose.corners.emplace_back(row);
    }
    // GAME-010: mesh slots compare their render vertices instead of corners.
    add_game_character_mesh_vertices(document, scene_, plan_, atlas_, character_, pose);
    add_game_character_solve_reference(document, plan_, atlas_, pose);  // GAME-011: bitwise solve
    add_game_character_order_reference(document, scene_, plan_, atlas_, pose);  // GAME-012: exact triangle order
    add_game_character_sequence_cels(document, scene_, plan_, atlas_, pose);  // GAME-033
    add_game_character_slot_order(document, plan_, atlas_, pose);  // GAME-035: exact slot order
    return pose;
  }

  // One Action as the only animation of a copy of the rest document: its enabled tracks become
  // timeline keys at Action-local frames. Every whole frame of the Action is compared; a looping
  // Action wraps at its duration, so its last frame is frame 0 again and is left out.
  void add_action(Reference& reference, const GameCharacterAction& action) {
    // GAME-040: a baked Action plays as the bake passes left it (game_character_bake.cpp).
    const auto baked = std::ranges::find(snapshot_.baked, action.id, &core::AnimationSource::id);
    const auto& sources = baked != snapshot_.baked.end() ? snapshot_.baked : snapshot_.source.animation_sources();
    const auto source = std::ranges::find(sources, action.id, &core::AnimationSource::id);
    if (source == sources.end()) throw std::runtime_error("The Action ‘" + action.name + "’ is missing.");
    auto shot = snapshot_.rest;
    auto& tracks = shot.document.mutable_animation_tracks();
    tracks.clear();
    for (auto track : source->tracks) {
      if (!track.enabled) continue;
      // Fresh ids: a timeline track may not share an id with its source's track.
      track.id = core::make_uuid_v7();
      for (auto& key : track.keys) {
        key.id = core::make_uuid_v7();
        key.frame -= source->range_start;
      }
      tracks.push_back(std::move(track));
    }
    // GAME-021: Spring, Delay and Spring Chain history starts at the playback start; the game
    // starts them at rest when the Action starts, so the playback range starts at frame 0.
    if (std::ranges::any_of(plan_.constraints.program, [](const GameCharacterConstraint& entry) {
          return vecto_runtime::is_stateful_constraint(entry.kind);
        })) {
      auto& document = shot.document;
      const auto timeline = document.timeline();
      (void)document.set_timeline(timeline.fps, 0, std::max(timeline.playback_end, 0));
      std::vector<std::pair<core::Uuid, core::TimelineIntent>> boards;
      for (const auto& board : document.artboards()) boards.emplace_back(board.id, board.timeline);
      for (const auto& [id, board] : boards)
        (void)document.set_artboard_timeline(id, board.fps, 0, std::max(board.playback_end, 0));
    }
    // GAME-033: the Action's Drawing Layer exposures play on their layers.
    apply_game_character_exposures(shot.document, plan_, *source);
    OutputEvaluation reuse;
    const auto last = static_cast<std::int64_t>(std::floor(action.duration + 1e-9));
    for (std::int64_t frame = 0; frame <= last; ++frame) {
      if (action.loop && frame > 0 && static_cast<double>(frame) >= action.duration - 1e-9) break;
      const auto sampled = evaluate(shot, frame, &reuse);
      // GAME-041: the Game Preview's Vecto picture of this frame.
      if (snapshot_.scene_sink) snapshot_.scene_sink(action.name, static_cast<double>(frame), scene_, character_);
      reference.poses.push_back(pose_of(sampled, action.name, static_cast<double>(frame)));
    }
  }

  // GAME-030 ------------------------------------------------------------------------
  const GameCharacterAction& action_named(std::string_view name) const {
    const auto found = std::ranges::find(plan_.actions, name, &GameCharacterAction::name);
    if (found == plan_.actions.end()) throw std::runtime_error("The Action ‘" + std::string(name) + "’ is not exported.");
    return *found;
  }

  // The source a crossfade places for `action` in the rest copy `document`: the Action itself, or
  // when the bake changed it (its layers merged, GAME-040), the baked Action made a source of its
  // own the way New Action from Range makes one, so both clips play what the file holds.
  core::Uuid playable_source(core::Document& document, const GameCharacterAction& action) {
    if (!document.find_animation_source(action.id))
      throw std::runtime_error("The Action ‘" + action.name + "’ is missing from the rest copy.");
    const auto baked = std::ranges::find(snapshot_.baked, action.id, &core::AnimationSource::id);
    if (baked == snapshot_.baked.end()) return action.id;
    auto& tracks = document.mutable_animation_tracks();
    tracks.clear();
    for (auto track : baked->tracks) {
      if (!track.enabled) continue;
      track.id = core::make_uuid_v7();
      for (auto& key : track.keys) key.id = core::make_uuid_v7();
      tracks.push_back(std::move(track));
    }
    core::Uuid source;
    core::Uuid clip;
    if (auto refusal = document.create_animation_action_from_range(
            plan_.root, {baked->range_start, baked->range_end}, baked->name, &source, &clip);
        !refusal.empty())
      throw std::runtime_error("The crossfade cannot play the baked ‘" + action.name + "’: " + refusal);
    // Only the new source is kept: its clip and the keys left at the range's ends go.
    (void)document.delete_animation_clip(clip);
    document.mutable_animation_tracks().clear();
    (void)document.set_animation_source_loop(source, baked->loop);
    return source;
  }

  // Vecto's clip crossfade: `from` placed at frame 0 and `to` at `to_start`, both with None on
  // both sides and no Blend In or Out, so their overlap [to_start, end) crossfades every channel
  // they move (animation_clip_mix). At scene frame f, `from` is at its frame f and `to` at
  // f - to_start; the runtime starts `to` with a mix of (end - to_start) frames.
  void add_crossfade(Reference& reference, const GameCharacterAction& from, const GameCharacterAction& to,
                     double to_start) {
    if (from.frame_rate != to.frame_rate)
      throw std::runtime_error("A crossfade reference needs two Actions with the same frame rate.");
    auto shot = snapshot_.rest;
    auto& document = shot.document;
    core::Uuid first;
    core::Uuid second;
    // Both sources first: New Action from Range refuses beside a placed clip.
    const auto from_source = playable_source(document, from);
    const auto to_source = playable_source(document, to);
    for (const auto& [action, source, start, created] :
         {std::tuple{&from, from_source, 0.0, &first}, std::tuple{&to, to_source, to_start, &second}}) {
      if (auto refusal = document.place_animation_source(source, std::nullopt, start, created); !refusal.empty())
        throw std::runtime_error("The crossfade reference cannot place ‘" + action->name + "’: " + refusal);
    }
    const auto* outgoing = document.find_animation_clip(first);
    const auto* incoming = document.find_animation_clip(second);
    const double end = std::min(outgoing->end, incoming->end);
    if (!(incoming->start > outgoing->start && end > incoming->start))
      throw std::runtime_error("The crossfade reference's clips do not overlap.");
    const double rate = to.frame_rate;
    OutputEvaluation reuse;
    for (auto frame = static_cast<std::int64_t>(std::ceil(incoming->start)); static_cast<double>(frame) < end; ++frame) {
      const double at = static_cast<double>(frame);
      if (at > from.duration + 1e-9 || at - to_start > to.duration + 1e-9) break;
      const auto sampled = evaluate(shot, frame, &reuse);
      auto pose = pose_of(sampled, from.name, at);
      pose.mix = vecto_runtime::tools::ReferenceMix{to.name, at - to_start, (end - incoming->start) / rate,
                                                    (at - incoming->start) / rate};
      reference.poses.push_back(std::move(pose));
    }
  }

  // GAME-042: `from` placed at frame 0 covering [0, duration + mix), on Repeat when it loops (the
  // mixer keeps playing the outgoing Action through the crossfade), and `to` placed at `from`'s
  // duration. Their overlap is the queue's crossfade: at scene frame f, `from` is at its frame f
  // (wrapped by Repeat) and `to` at f - duration, `elapsed` seconds into a mix of `mix` seconds.
  void add_queue(Reference& reference, const GameCharacterAction& from, const GameCharacterAction& to, double mix) {
    if (from.frame_rate != to.frame_rate)
      throw std::runtime_error("The crossfade is compared only between Actions with the same frame rate.");
    const double rate = to.frame_rate;
    const double to_start = from.duration;
    const double end = to_start + mix * rate;
    auto shot = snapshot_.rest;
    auto& document = shot.document;
    // Spring, Delay and Spring Chain history starts at frame 0, where the game starts `from` (add_action).
    if (std::ranges::any_of(plan_.constraints.program, [](const GameCharacterConstraint& entry) {
          return vecto_runtime::is_stateful_constraint(entry.kind);
        })) {
      const auto last = static_cast<std::int32_t>(std::ceil(end));
      const auto timeline = document.timeline();
      (void)document.set_timeline(timeline.fps, 0, std::max(timeline.playback_end, last));
      std::vector<std::pair<core::Uuid, core::TimelineIntent>> boards;
      for (const auto& board : document.artboards()) boards.emplace_back(board.id, board.timeline);
      for (const auto& [id, board] : boards)
        (void)document.set_artboard_timeline(id, board.fps, 0, std::max(board.playback_end, last));
    }
    core::Uuid first;
    core::Uuid second;
    // Both sources first: New Action from Range refuses beside a placed clip.
    const auto from_source = playable_source(document, from);
    const auto to_source = playable_source(document, to);
    for (const auto& [action, source, start, created] :
         {std::tuple{&from, from_source, 0.0, &first}, std::tuple{&to, to_source, to_start, &second}}) {
      if (auto refusal = document.place_animation_source(source, std::nullopt, start, created); !refusal.empty())
        throw std::runtime_error("The crossfade cannot place ‘" + action->name + "’: " + refusal);
    }
    auto timing = core::animation_clip_timing(*document.find_animation_clip(first));
    timing.repeat = from.loop;
    timing.end = end;
    if (auto refusal = document.set_animation_clip_timings({{first, timing}}); !refusal.empty())
      throw std::runtime_error("The crossfade cannot extend ‘" + from.name + "’: " + refusal);
    OutputEvaluation reuse;
    for (auto frame = static_cast<std::int64_t>(std::ceil(to_start - 1e-9)); static_cast<double>(frame) < end; ++frame) {
      const double at = static_cast<double>(frame);
      if (at - to_start > to.duration + 1e-9) break;
      const auto sampled = evaluate(shot, frame, &reuse);
      if (snapshot_.scene_sink) snapshot_.scene_sink(from.name, at, scene_, character_);
      auto pose = pose_of(sampled, from.name, at);
      pose.mix = vecto_runtime::tools::ReferenceMix{to.name, at - to_start, mix, (at - to_start) / rate};
      reference.poses.push_back(std::move(pose));
    }
  }

  struct Corners final {
    std::array<Point, 4> points{};  // rest, document world space
    AffineTransform from_rest{};    // the cutout's rest world matrix, inverted
  };

  GameCharacterSnapshot& snapshot_;
  const GameCharacterPlan& plan_;
  const GameCharacterAtlas& atlas_;
  std::stop_token stop_;
  AffineTransform character_{};
  std::vector<Corners> rest_corners_;
  core::EvaluatedScene scene_;  // GAME-010: the last evaluated scene
  std::vector<GameCharacterSequenceRest> sequence_rest_;  // GAME-033: rest corners per cel
};

// Plain decimal text with two significant digits: 0.000012, 0.0021, 1.5.
std::string units_text(double value) {
  if (!(value > 0)) return "0";
  const int digits = std::clamp(1 - static_cast<int>(std::floor(std::log10(value))), 0, 12);
  char text[48];
  std::snprintf(text, sizeof text, "%.*f", digits, value);
  std::string out = text;
  if (out.find('.') != std::string::npos) {
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
  }
  return out;
}

std::string where_text(const GameCharacterConformance& result) {
  if (result.action.empty()) return "rest pose";
  char frame[32];
  std::snprintf(frame, sizeof frame, "%g", result.frame);
  return "frame " + std::string(frame) + " of " + result.action;
}

}  // namespace

vecto_runtime::tools::Reference game_character_reference(GameCharacterSnapshot& snapshot, const GameCharacterPlan& plan,
                                                          const GameCharacterAtlas& atlas, std::stop_token stop) {
  if (plan.nodes.empty()) return {};
  return ReferenceBuilder(snapshot, plan, atlas, std::move(stop)).run();
}

vecto_runtime::tools::Reference game_character_crossfade_reference(GameCharacterSnapshot& snapshot,
                                                                    const GameCharacterPlan& plan,
                                                                    const GameCharacterAtlas& atlas, std::string_view from,
                                                                    std::string_view to, double to_start,
                                                                    std::stop_token stop) {
  if (plan.nodes.empty()) return {};
  return ReferenceBuilder(snapshot, plan, atlas, std::move(stop)).run_crossfade(from, to, to_start);
}

// GAME-042: the Game Preview's blend.
vecto_runtime::tools::Reference game_character_queue_reference(GameCharacterSnapshot& snapshot,
                                                                const GameCharacterPlan& plan,
                                                                const GameCharacterAtlas& atlas, std::string_view from,
                                                                std::string_view to, double mix, std::stop_token stop) {
  if (plan.nodes.empty()) return {};
  return ReferenceBuilder(snapshot, plan, atlas, std::move(stop)).run_queue(from, to, mix);
}

GameCharacterConformance check_game_character(const vecto_runtime::tools::Reference& reference,
                                              std::span<const std::uint8_t> binary) {
  GameCharacterConformance result;
  vecto_runtime::Character character;
  if (const auto status = vecto_runtime::Character::load(binary, character); !status.ok()) {
    result.error = "the runtime rejects the binary: " + status.message;
    return result;
  }
  const auto compared = vecto_runtime::tools::conform(reference, character, vecto_runtime::tools::Tolerance::same_machine);
  result.passed = compared.passed;
  result.error = compared.error;
  result.poses = compared.poses;
  result.values = compared.values;
  result.largest = compared.largest;
  result.allowed = compared.position_limit;
  result.action = compared.action;
  result.frame = compared.frame;
  result.element = compared.element;
  result.quantity = compared.quantity;
  result.largest_linear = compared.largest_linear;
  result.failures = compared.failures;
  result.first_failure = compared.first_failure;
  // GAME-010.
  result.largest_outline = compared.largest_outline;
  result.outline_action = compared.outline_action;
  result.outline_frame = compared.outline_frame;
  result.outline_element = compared.outline_element;
  result.solve_values = compared.solve_values;            // GAME-011
  result.solve_differences = compared.solve_differences;  // GAME-011
  // GAME-013: corrected meshes against the drift their file states.
  result.drift_values = compared.drift_values;
  result.largest_drift = compared.largest_drift;
  result.drift_limit = compared.drift_limit;
  result.order_values = compared.order_values;            // GAME-012
  result.order_differences = compared.order_differences;  // GAME-012
  result.order_drift = compared.order_drift;              // GAME-012
  // GAME-022: Path Follow positions against the path tolerance.
  result.path_values = compared.path_values;
  result.largest_path = compared.largest_path;
  result.path_limit = compared.position_limit + compared.path_limit;
  return result;
}

std::string game_character_conformance_line(const GameCharacterConformance& result) {
  if (!result.error.empty()) return "Not checked against the runtime: " + result.error + ".";
  const auto largest = "Checked against the runtime: largest difference " + units_text(result.largest) + " px (" +
                       where_text(result) + ")";
  // GAME-022: Path Follow positions are compared within the path tolerance.
  const auto path = result.path_values == 0 ? std::string() :
      " Path Follow positions: largest difference " + units_text(result.largest_path) + " px (allowed " +
          units_text(result.path_limit) + ").";
  if (result.passed) return largest + "." + path;
  if (result.largest > result.allowed)
    return largest + ", more than the allowed " + units_text(result.allowed) + " px.";
  return "Checked against the runtime: " + result.first_failure + ".";
}

}  // namespace vecto::application
