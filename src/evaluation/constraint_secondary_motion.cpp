#include "constraint_secondary_motion.hpp"

#include "physics_constraint_motion.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_change_log.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto_runtime_rig/secondary_math.hpp"  // GAME-021

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <unordered_set>

namespace vecto::core {
namespace {
// About 64 MB of resumable states; past it every other checkpoint is dropped.
constexpr std::size_t kCheckpointBudget = std::size_t(64) << 20;
constexpr int kLoopCycles = 4;          // most playback cycles a Loop warm-up steps
constexpr double kLoopTolerance = 0.01;  // px or degrees (and per second) between cycle starts

using Channels = ConstraintSecondaryMotion::Channels;
using SpringState = ConstraintSecondaryMotion::SpringState;
using Sample = ConstraintSecondaryMotion::Sample;
using State = ConstraintSecondaryMotion::State;
namespace rig = vecto_runtime::rig;

std::vector<ConstraintSecondaryMotion::Tag> history_tags(const Document& document) {
  std::vector<ConstraintSecondaryMotion::Tag> tags;
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags)
      if (constraint_kind_has_history(tag.kind)) tags.push_back({stack.owner, tag.id, tag.kind});
  return tags;
}

ConstraintSecondaryMotion::Clock clock_of(const TimelineIntent& timeline) {
  return {timeline.fps > 0 ? timeline.fps : 30.0, timeline.playback_start,
          std::max<std::int64_t>(timeline.playback_end, timeline.playback_start)};
}
ConstraintSecondaryMotion::Clock clock_of(const Document& document, const Uuid& owner) {
  const auto* board = document.owning_artboard(owner);
  return clock_of(board ? board->timeline : document.timeline());
}

std::vector<AnimationTrack> closure_tracks(const Document& document, const std::vector<Uuid>& closure) {
  const std::unordered_set<Uuid> nodes(closure.begin(), closure.end());
  std::vector<AnimationTrack> tracks;
  for (const auto& track : document.composed_read_animation_tracks())
    if (nodes.contains(track.owner)) tracks.push_back(track);
  return tracks;
}

// FNV-1a over the incoming poses: checkpoints remember it to verify a resume.
std::uint64_t hash_of(const std::vector<Sample>& samples) {
  std::uint64_t hash = 1469598103934665603ull;
  const auto mix = [&](double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value == 0 ? 0.0 : value);
    for (int i = 0; i < 8; ++i) hash = (hash ^ ((bits >> (8 * i)) & 0xff)) * 1099511628211ull;
  };
  for (const auto& sample : samples) {
    mix(sample.valid ? 1 : 0);
    for (const double value : sample.pose) mix(value);
    for (const auto& joint : sample.chain.joints) { mix(joint.x); mix(joint.y); }
    for (const double value : sample.chain.low) mix(value);
    for (const double value : sample.chain.high) mix(value);
    mix(sample.chain.down.x);
    mix(sample.chain.down.y);
  }
  return hash;
}

std::size_t state_bytes(const std::vector<State>& states) {
  std::size_t bytes = states.size() * sizeof(State);
  for (const auto& state : states) bytes += 3 * state.chain.joints.size() * sizeof(Point);
  return bytes;
}

void spring_offset(const SpringState& state, ConstraintSecondaryOffset& offset) {
  offset.position = {state.position[0] - state.target[0], state.position[1] - state.target[1]};
  offset.rotation = state.position[2] - state.target[2];
  offset.scale = {std::abs(state.target[3]) > 1e-12 ? state.position[3] / state.target[3] : 1.0,
                  std::abs(state.target[4]) > 1e-12 ? state.position[4] / state.target[4] : 1.0};
}

// Moves a state reached one cycle later onto the start, keeping its deviation from the
// animation and its velocities (Loop).
void rebase_spring(SpringState& state, const SpringState& later) {
  if (!later.rested || !state.rested) return;
  for (std::size_t c = 0; c < 5; ++c) state.position[c] = state.target[c] + (later.position[c] - later.target[c]);
  state.velocity = later.velocity;
}
// The largest change of a position (px, degrees) or of a velocity over one second.
double change(const std::vector<ConstraintSecondaryMotion::State>& a,
              const std::vector<ConstraintSecondaryMotion::State>& b) {
  double most = 0;
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
    for (std::size_t c = 0; c < 5; ++c)
      most = std::max({most, std::abs(a[i].spring.position[c] - b[i].spring.position[c]),
                       std::abs(a[i].spring.velocity[c] - b[i].spring.velocity[c])});
    const auto& p = a[i].chain;
    const auto& q = b[i].chain;
    if (p.joints.size() != q.joints.size() || p.velocities.size() != q.velocities.size()) return std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < p.joints.size(); ++j)
      most = std::max({most, std::hypot(p.joints[j].x - q.joints[j].x, p.joints[j].y - q.joints[j].y),
                       std::hypot(p.velocities[j].x - q.velocities[j].x, p.velocities[j].y - q.velocities[j].y)});
  }
  return most;
}
void rebase_chain(SpringChainState& state, const SpringChainState& later) {
  if (!later.rested || !state.rested || later.joints.size() != state.joints.size()) return;
  for (std::size_t j = 0; j < state.joints.size(); ++j)
    state.joints[j] = {state.targets[j].x + later.joints[j].x - later.targets[j].x,
                       state.targets[j].y + later.joints[j].y - later.targets[j].y};
  state.velocities = later.velocities;
}
}  // namespace

void rest_spring(SpringState& state, const Sample& sample) noexcept {
  state.position = state.target = sample.pose;
  state.velocity = {};
  state.rested = true;
}

void advance_spring(SpringState& state, const Sample& to, double seconds) noexcept {
  if (!to.valid || seconds <= 0) return;
  // An owner without a pose at the start (or since) starts at rest when it gains one.
  if (!state.rested) return rest_spring(state, to);
  // The target moves linearly from the state's target, unwrapping its rotation.
  Channels from = state.target, goal = to.pose;
  goal[2] = from[2] + std::remainder(goal[2] - from[2], 360.0);
  const auto& settings = to.settings;
  // GAME-021: the substep math is shared with the game runtime (runtime/rig secondary_math).
  rig::SpringSettings spring;
  spring.omega = 2 * std::numbers::pi * settings.frequency;
  spring.damping = settings.damping;
  spring.max_distance = settings.max_distance;
  spring.max_angle = settings.max_angle;
  spring.mask = {to.channels.position_x, to.channels.position_y, to.channels.rotation, to.channels.scale_x,
                 to.channels.scale_y};
  const auto substeps = rig::secondary_substeps(seconds, spring.omega);
  const double h = seconds / substeps;
  Channels target_velocity{};
  for (std::size_t c = 0; c < 5; ++c) target_velocity[c] = (goal[c] - from[c]) / seconds;
  for (int i = 1; i <= int(substeps); ++i) {
    const double share = double(i) / substeps;
    Channels target{};
    for (std::size_t c = 0; c < 5; ++c) target[c] = from[c] + (goal[c] - from[c]) * share;
    rig::spring_substep(state.position.data(), state.velocity.data(), target.data(), target_velocity.data(), spring, h);
  }
  state.target = goal;
}

std::optional<double> earliest_changed_frame(const std::vector<AnimationTrack>& before,
                                             const std::vector<AnimationTrack>& after) {
  if (before.size() != after.size()) return std::nullopt;
  double earliest = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < before.size(); ++i) {
    const auto& a = before[i];
    const auto& b = after[i];
    if (a.id != b.id || a.owner != b.owner || a.property != b.property || a.value_type != b.value_type ||
        a.enabled != b.enabled || a.color_hue_route != b.color_hue_route || a.settings != b.settings)
      return std::nullopt;
    if (a.keys == b.keys) continue;
    // Before the first key a held value is the first key's; other extrapolations reach back.
    if (a.settings.before != AnimationExtrapolation::hold) return std::nullopt;
    std::size_t k = 0;
    while (k < a.keys.size() && k < b.keys.size() && a.keys[k] == b.keys[k]) ++k;
    // Key k's change reaches the segment before it and, through key k - 1's automatic
    // tangent, the one before that.
    if (k < 2) return std::nullopt;
    earliest = std::min(earliest, a.keys[k - 2].frame);
  }
  if (!std::isfinite(earliest)) return std::nullopt;
  return earliest;
}

ConstraintSecondaryMotion::Structure ConstraintSecondaryMotion::structure(const Document& document) const {
  Structure result;
  result.bones.assign(tags_.size(), {});
  result.closures.assign(tags_.size(), {});
  result.notes.assign(tags_.size(), {});
  std::unordered_set<Uuid> seen;
  for (std::size_t i = 0; i < tags_.size(); ++i) {
    const auto& tag = tags_[i];
    const auto found = constraint_motion_closure(document, tag.owner);
    for (const auto& node : found.nodes) {
      result.closures[i].insert(node);
      if (seen.insert(node).second) result.closure.push_back(node);
    }
    if (!found.graph_writer.empty())
      result.notes[i] = found.graph_writer + "; this tag's secondary motion does not include that graph's motion";
    if (tag.kind == ObjectConstraintKind::spring_chain)
      if (const auto* value = document.object_constraints.tag(tag.id))
        result.bones[i] = constraint_chain_bones(document, tag.owner, *value);
  }
  return result;
}

std::vector<ConstraintSecondaryMotion::Tag> ConstraintSecondaryMotion::clock_tags(const Document& document) const {
  auto tags = history_tags(document);
  if (filtered_) std::erase_if(tags, [&](const Tag& tag) { return !(clock_of(document, tag.owner) == clock_); });
  return tags;
}

void ConstraintSecondaryMotion::reset(const Document& document) {
  tags_ = clock_tags(document);
  owners_.clear();
  for (const auto& tag : tags_)
    if (std::ranges::find(owners_, tag.owner) == owners_.end()) owners_.push_back(tag.owner);
  auto found = structure(document);
  bones_ = std::move(found.bones);
  closure_ = std::move(found.closure);
  notes_ = std::move(found.notes);
  const auto& closures = found.closures;
  // Cascade levels: a tag reads the results of the tags whose owners its closure
  // reaches and of the tags above it in its own stack (tags_ keeps stack order).
  // Cycles are broken where they close.
  levels_.assign(tags_.size(), 0);
  std::vector<std::uint8_t> visit(tags_.size(), 0);
  const auto level = [&](auto&& self, std::size_t i) -> std::optional<std::size_t> {
    if (visit[i] == 2) return levels_[i];
    if (visit[i] == 1) return std::nullopt;
    visit[i] = 1;
    std::size_t result = 0;
    for (std::size_t j = 0; j < tags_.size(); ++j) {
      const bool same = tags_[j].owner == tags_[i].owner;
      if (j == i || (same ? j > i : !closures[i].contains(tags_[j].owner))) continue;
      if (const auto upstream = self(self, j)) result = std::max(result, *upstream + 1);
    }
    visit[i] = 2;
    return levels_[i] = result;
  };
  level_count_ = 0;
  for (std::size_t i = 0; i < tags_.size(); ++i) level_count_ = std::max(level_count_, *level(level, i) + 1);
  tracks_ = closure_tracks(document, closure_);
  loop_ = false;
  document_id_ = document.id();
  revision_ = document.mutation_revision();
  fps_ = clock_.fps;
  start_ = clock_.start;
  end_ = clock_.end;
  checkpoints_.clear();
  interval_ = 8;
  cursor_frame_.reset();
  cursor_.clear();
}

bool ConstraintSecondaryMotion::keep(const Document& document) {
  if (document_id_ != document.id() || fps_ != clock_.fps || start_ != clock_.start ||
      clock_tags(document) != tags_ || (loop_ && end_ != clock_.end))
    return false;
  if (revision_ == document.mutation_revision()) return true;
  if (revision_ > document.mutation_revision()) return false;
  // Edits outside every owner's closure keep the history.
  const auto changes = document.changes_since(revision_);
  if (!changes || changes->unattributed) return false;
  const std::unordered_set<Uuid> closure(closure_.begin(), closure_.end());
  if (std::ranges::any_of(changes->nodes, [&](const Uuid& node) { return closure.contains(node); })) {
    // Key edits resume from the last checkpoint before the first frame they can change,
    // provided the incoming poses there are unchanged (other edits reach every frame).
    if (loop_) return false;
    // The chains and closures must be the same (an End Bone or target edit resets).
    if (auto found = structure(document); found.bones != bones_ || found.closure != closure_) return false;
    auto tracks = closure_tracks(document, closure_);
    const auto earliest = earliest_changed_frame(tracks_, tracks);
    if (!earliest) return false;
    const auto found = std::ranges::find_if(checkpoints_.rbegin(), checkpoints_.rend(), [&](const Checkpoint& checkpoint) {
      return double(checkpoint.frame) <= std::floor(*earliest);
    });
    if (found == checkpoints_.rend() || hash_of(sample(document, double(found->frame), {})) != found->base) return false;
    const auto frame = found->frame;
    std::erase_if(checkpoints_, [&](const Checkpoint& checkpoint) { return checkpoint.frame > frame; });
    if (cursor_frame_ && *cursor_frame_ > frame) cursor_frame_.reset();
    tracks_ = std::move(tracks);
  }
  revision_ = document.mutation_revision();
  return true;
}

void ConstraintSecondaryMotion::annotate(std::vector<ConstraintTagState>& states) const {
  for (std::size_t i = 0; i < tags_.size() && i < notes_.size(); ++i) {
    if (notes_[i].empty()) continue;
    for (auto& state : states)
      if (state.tag == tags_[i].id && state.note.empty()) state.note = notes_[i];
  }
  for (const auto& history : clocks_) history->annotate(states);
}

std::vector<Sample> ConstraintSecondaryMotion::sample(const Document& authored, double frame,
                                                      std::span<const ConstraintSecondaryOffset> upstream) {
  ++samples_;
  auto work = sampled_owners_at_frame(authored, frame, closure_).scratch();
  EvalContext fields;
  fields.authored = &authored;
  fields.sampled = &work;
  fields.frame = frame;
  std::vector<Uuid> changed;
  // Tags without a result in `upstream` publish their incoming pose.
  const auto solved = solve_object_constraints(work, fields, {}, changed, {.owners = owners_, .secondary = upstream});
  std::vector<Sample> result(tags_.size());
  for (std::size_t i = 0; i < tags_.size(); ++i) {
    const auto* state = constraint_tag_state(solved, tags_[i].id);
    const auto* tag = work.object_constraints.tag(tags_[i].id);
    const auto* transform = work.transform_of(tags_[i].owner);
    if (!state || !tag || !transform) continue;
    const auto pose = constraint_pose(state->incoming, transform->origin);
    result[i] = {{pose.position.x, pose.position.y, pose.rotation, pose.scale.x, pose.scale.y}, true, tag->settings,
                 tag->channels, {}};
    if (tags_[i].kind == ObjectConstraintKind::spring_chain) {
      result[i].chain = spring_chain_pose(work, bones_[i], *tag);
      result[i].valid = result[i].chain.joints.size() >= 2;
    }
  }
  return result;
}

bool ConstraintSecondaryMotion::has_state() const noexcept {
  return std::ranges::any_of(tags_, [](const Tag& tag) { return tag.kind != ObjectConstraintKind::delay; });
}

std::vector<ConstraintSecondaryOffset> ConstraintSecondaryMotion::advance(const Document& authored,
                                                                          std::vector<State>& states, double frame,
                                                                          double seconds, bool delays,
                                                                          std::uint64_t* base) {
  std::vector<ConstraintSecondaryOffset> result(tags_.size());
  for (std::size_t i = 0; i < tags_.size(); ++i) result[i].tag = tags_[i].id;
  std::vector<ConstraintSecondaryOffset> upstream;
  std::vector<Sample> incoming;  // without history results (level 0's sample)
  std::map<double, std::vector<Sample>> earlier;
  for (std::size_t level = 0; level < level_count_; ++level) {
    // Springs read this level's incoming poses only to step; Delays read their own.
    const auto evaluated = [&](std::size_t i) {
      return levels_[i] == level && tags_[i].kind == ObjectConstraintKind::delay && (delays || level + 1 < level_count_);
    };
    bool stepped = false;
    for (std::size_t i = 0; i < tags_.size(); ++i)
      stepped = stepped || (seconds > 0 && levels_[i] == level && tags_[i].kind != ObjectConstraintKind::delay);
    std::vector<Sample> samples;
    if (stepped || (level == 0 && base)) samples = sample(authored, frame, upstream);
    if (level == 0 && !samples.empty()) {
      incoming = samples;
      if (base) *base = hash_of(samples);
    }
    for (std::size_t i = 0; i < tags_.size(); ++i)
      if (evaluated(i) && incoming.empty()) incoming = sample(authored, frame, {});
    for (std::size_t i = 0; i < tags_.size(); ++i) {
      if (levels_[i] != level) continue;
      auto& offset = result[i];
      switch (tags_[i].kind) {
        case ObjectConstraintKind::spring:
          if (!samples.empty()) advance_spring(states[i].spring, samples[i], seconds);
          if (states[i].spring.rested) spring_offset(states[i].spring, offset);
          break;
        case ObjectConstraintKind::spring_chain:
          if (!samples.empty() && samples[i].valid)
            advance_spring_chain(states[i].chain, samples[i].chain, samples[i].settings, seconds);
          spring_chain_offsets(states[i].chain, offset.chain_rotations, offset.chain_stretches);
          break;
        default: {
          // Delay: its own incoming pose at time - delay, relative to the pose now.
          if (!evaluated(i) || !incoming[i].valid) break;
          const double then = std::max(frame - incoming[i].settings.delay * fps_, double(start_));
          auto found = earlier.find(then);
          if (found == earlier.end()) found = earlier.emplace(then, sample(authored, then, {})).first;
          const auto& past = found->second[i];
          if (!past.valid) break;
          const auto& now = incoming[i].pose;
          const auto& mask = incoming[i].channels;
          if (mask.position_x) offset.position.x = past.pose[0] - now[0];
          if (mask.position_y) offset.position.y = past.pose[1] - now[1];
          if (mask.rotation) offset.rotation = std::remainder(past.pose[2] - now[2], 360.0);
          if (mask.scale_x && std::abs(now[3]) > 1e-12) offset.scale.x = past.pose[3] / now[3];
          if (mask.scale_y && std::abs(now[4]) > 1e-12) offset.scale.y = past.pose[4] / now[4];
        }
      }
    }
    if (level + 1 < level_count_)
      for (std::size_t i = 0; i < tags_.size(); ++i)
        if (levels_[i] == level) upstream.push_back(result[i]);
  }
  return result;
}

std::vector<State> ConstraintSecondaryMotion::start_states(const Document& authored, std::uint64_t& base) {
  // Every result is the identity at the start, so one sample rests every level.
  const auto first = sample(authored, double(start_), {});
  base = hash_of(first);
  std::vector<State> states(tags_.size());
  loop_ = false;
  for (std::size_t i = 0; i < tags_.size(); ++i) {
    if (!first[i].valid) continue;
    loop_ = loop_ || (first[i].settings.loop && tags_[i].kind != ObjectConstraintKind::delay);
    if (tags_[i].kind == ObjectConstraintKind::spring) rest_spring(states[i].spring, first[i]);
    if (tags_[i].kind != ObjectConstraintKind::spring_chain) continue;
    rest_spring_chain(states[i].chain, first[i].chain);
    // Pre-roll: hold the start pose so the chain settles under gravity.
    for (double left = first[i].settings.pre_roll; left > 1e-9; left -= 1 / fps_)
      advance_spring_chain(states[i].chain, first[i].chain, first[i].settings, std::min(left, 1 / fps_));
  }
  if (!loop_) return states;
  // Loop: each looping tag starts from where it is one playback cycle later, cycle after
  // cycle until that start repeats (a chain's joints can take a few cycles to agree).
  auto current = states;
  for (int cycle = 0; cycle < kLoopCycles; ++cycle) {
    auto later = current;
    for (auto frame = start_ + 1; frame <= end_ + 1; ++frame)
      (void)advance(authored, later, double(frame), 1 / fps_, false, nullptr);
    auto next = states;
    for (std::size_t i = 0; i < tags_.size(); ++i) {
      if (!first[i].valid || !first[i].settings.loop) continue;
      if (tags_[i].kind == ObjectConstraintKind::spring) rebase_spring(next[i].spring, later[i].spring);
      if (tags_[i].kind == ObjectConstraintKind::spring_chain) rebase_chain(next[i].chain, later[i].chain);
    }
    const bool repeated = change(current, next) < kLoopTolerance;
    current = std::move(next);
    if (repeated) break;
  }
  return current;
}

void ConstraintSecondaryMotion::remember(std::int64_t frame, const std::vector<State>& states, std::uint64_t base) {
  if ((frame - start_) % interval_ != 0 || (!checkpoints_.empty() && checkpoints_.back().frame >= frame)) return;
  checkpoints_.push_back({frame, states, base});
  // Keep the budget: thin to every other checkpoint and double the interval.
  while (checkpoints_.size() > 2 && checkpoints_.size() * std::max<std::size_t>(state_bytes(states), 1) > kCheckpointBudget) {
    std::vector<Checkpoint> kept;
    for (std::size_t i = 0; i < checkpoints_.size(); i += 2) kept.push_back(std::move(checkpoints_[i]));
    checkpoints_ = std::move(kept);
    interval_ *= 2;
  }
}

std::vector<ConstraintSecondaryOffset> ConstraintSecondaryMotion::offsets(const Document& authored, double frame) {
  // Each tag runs on its artboard's clock. One clock (the usual case, even across
  // boards) keeps one history; differing clocks keep one history each.
  std::vector<Clock> clocks;
  for (const auto& tag : history_tags(authored))
    if (const auto clock = clock_of(authored, tag.owner); std::ranges::find(clocks, clock) == clocks.end())
      clocks.push_back(clock);
  if (clocks.size() <= 1) {
    clocks_.clear();
    clock_ = clocks.empty() ? clock_of(authored.timeline()) : clocks.front();
    return offsets_on(authored, frame);
  }
  // This history is unused meanwhile: rebuild it on a return to one clock.
  document_id_ = {};
  tags_.clear();
  std::erase_if(clocks_, [&](const auto& history) { return std::ranges::find(clocks, history->clock_) == clocks.end(); });
  std::vector<ConstraintSecondaryOffset> result;
  for (const auto& clock : clocks) {
    auto found = std::ranges::find_if(clocks_, [&](const auto& history) { return history->clock_ == clock; });
    if (found == clocks_.end()) {
      auto history = std::make_unique<ConstraintSecondaryMotion>();
      history->clock_ = clock;
      history->filtered_ = true;
      clocks_.push_back(std::move(history));
      found = std::prev(clocks_.end());
    }
    auto part = (*found)->offsets_on(authored, frame);
    result.insert(result.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
  }
  return result;
}

std::vector<ConstraintSecondaryOffset> ConstraintSecondaryMotion::offsets_on(const Document& authored, double frame) {
  if (!keep(authored)) reset(authored);
  if (tags_.empty() || !std::isfinite(frame)) return {};
  // Before the start every tag holds its incoming pose.
  const double at = std::max(frame, double(start_));
  if (!has_state()) {
    std::vector<State> none(tags_.size());
    return advance(authored, none, at, 0, true, nullptr);
  }
  const auto whole = std::int64_t(std::floor(at));
  // Resume from the cursor going forward, else from the last checkpoint at or before.
  if (!cursor_frame_ || *cursor_frame_ > whole || whole - *cursor_frame_ > 4 * interval_) {
    const auto found = std::ranges::find_if(checkpoints_.rbegin(), checkpoints_.rend(),
                                            [&](const Checkpoint& checkpoint) { return checkpoint.frame <= whole; });
    if (found != checkpoints_.rend() && (!cursor_frame_ || *cursor_frame_ > whole || found->frame > *cursor_frame_)) {
      cursor_frame_ = found->frame;
      cursor_ = found->states;
    } else if (!cursor_frame_ || *cursor_frame_ > whole) {
      std::uint64_t base{};
      cursor_ = start_states(authored, base);
      cursor_frame_ = start_;
      remember(start_, cursor_, base);
    }
  }
  std::optional<std::vector<ConstraintSecondaryOffset>> result;
  while (*cursor_frame_ < whole) {
    const bool last = *cursor_frame_ + 1 == whole && at == double(whole);
    std::uint64_t base{};
    auto stepped = advance(authored, cursor_, double(*cursor_frame_ + 1), 1 / fps_, last, &base);
    ++*cursor_frame_;
    remember(*cursor_frame_, cursor_, base);
    if (last) result = std::move(stepped);
  }
  if (result) return std::move(*result);
  // The cursor's frame itself, or a fraction past it.
  auto states = cursor_;
  return advance(authored, states, at, (at - double(whole)) / fps_, true, nullptr);
}

}  // namespace vecto::core
