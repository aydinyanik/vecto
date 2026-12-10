// The mixer (runtime/spec/format.md, section "Mixing"). Blending follows Vecto's clip
// crossfade (animation_clip_mix): a smoothstep weight, the outgoing side keeps playing,
// numbers mix by weight, step values switch where a side reaches half the weight.

#include "vecto_runtime/mixer.hpp"

#include "vecto_runtime/instance.hpp"
#include "vecto_runtime/sampling.hpp"

#include <algorithm>
#include <cmath>

namespace vecto_runtime {

namespace {

// Value slots per node: translate_x, translate_y, rotate, scale_x, scale_y, stretch.
constexpr std::uint32_t kNodeSlots = 6;
// Value slots per slot: attachment, color_r, color_g, color_b, color_a, visible.
constexpr std::uint32_t kSlotSlots = 6;

// Vecto's crossfade curve (animation_clips.cpp, smoothstep).
double smoothstep(double x) noexcept {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * (3.0 - 2.0 * x);
}

// GAME-033: one value slot per slot for its sequence_frame channel (a step channel),
// after the node and slot values and GAME-020's constraint Strength values.
std::uint32_t sequence_values_base(const Character& character) noexcept {
  return character.node_count() * kNodeSlots + character.slot_count() * kSlotSlots + character.constraint_count();
}

// GAME-012: one value slot per node for its in_front channel (a number, blended as Vecto's
// clip crossfade blends it), after GAME-033's sequence_frame values.
std::uint32_t in_front_values_base(const Character& character) noexcept {
  return sequence_values_base(character) + character.slot_count();
}

// GAME-022: control values, pose weights and Path Follow progress (numbers), after GAME-012's
// in_front values.
std::uint32_t control_values_base(const Character& character) noexcept {
  return in_front_values_base(character) + character.node_count();
}

// GAME-032: one value slot for the Active Skin track (a step channel), after GAME-022's values.
std::uint32_t skin_value_slot(const Character& character) noexcept {
  return control_values_base(character) + control_slot_count(character);
}

// GAME-035: one value slot per Draw Order entry (a step channel), after GAME-032's Active Skin.
std::uint32_t draw_order_values_base(const Character& character) noexcept {
  return skin_value_slot(character) + 1;
}

// GAME-035: the Draw Order entry a draw_order track sets, or kNone.
std::uint32_t draw_order_entry_of(const Character& character, const TrackRecord& track) noexcept {
  for (std::uint32_t entry = 0; entry < character.draw_order_count(); ++entry) {
    const DrawOrderRecord record = character.draw_order(entry);
    if (record.target_kind == track.target_kind && record.target == track.target) {
      return entry;
    }
  }
  return kNone;
}

}  // namespace

Mixer::Mixer(const Character& character) : character_(&character) {
  const std::size_t slots = std::size_t(character.node_count()) * kNodeSlots +
                            std::size_t(character.slot_count()) * kSlotSlots +
                            character.constraint_count() +  // GAME-020: one Strength per constraint
                            std::size_t(character.slot_count()) +  // GAME-033: sequence_frame
                            std::size_t(character.node_count()) +  // GAME-012: in_front
                            control_slot_count(character) +        // GAME-022: controls, poses, progress
                            1 +                                    // GAME-032: Active Skin
                            character.draw_order_count();          // GAME-035: Draw Order entries
  base_.resize(slots);
  value_.resize(slots);
  sample_.resize(slots);
  touched_mark_.resize(slots);
  sample_mark_.resize(slots);
  touched_.reserve(slots);
}

// --- Crossfade table ----------------------------------------------------------------

void Mixer::set_default_mix(double seconds) noexcept {
  default_mix_ = std::isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;
}

void Mixer::set_mix(std::uint32_t from, std::uint32_t to, double seconds) {
  const auto found = std::find_if(table_.begin(), table_.end(), [&](const MixEntry& entry) {
    return entry.from == from && entry.to == to;
  });
  if (!std::isfinite(seconds) || seconds < 0.0) {
    if (found != table_.end()) {
      table_.erase(found);
    }
    return;
  }
  if (found != table_.end()) {
    found->seconds = seconds;
  } else {
    table_.push_back(MixEntry{from, to, seconds});
  }
}

bool Mixer::set_mix(std::string_view from, std::string_view to, double seconds) {
  if (character_ == nullptr) {
    return false;
  }
  const std::uint32_t from_index = from.empty() ? kNone : character_->find_action(from);
  const std::uint32_t to_index = to.empty() ? kNone : character_->find_action(to);
  if ((!from.empty() && from_index == kNone) || (!to.empty() && to_index == kNone)) {
    return false;
  }
  set_mix(from_index, to_index, seconds);
  return true;
}

double Mixer::mix_time(std::uint32_t from, std::uint32_t to) const noexcept {
  for (const MixEntry& entry : table_) {
    if (entry.from == from && entry.to == to) {
      return entry.seconds;
    }
  }
  return default_mix_;
}

// --- Tracks -------------------------------------------------------------------------

Mixer::Track* Mixer::track_at(std::uint32_t track) {
  if (character_ == nullptr || track >= kMaxTracks) {
    return nullptr;
  }
  if (track >= tracks_.size()) {
    const std::size_t first_new = tracks_.size();
    tracks_.resize(std::size_t(track) + 1);
    for (std::size_t index = first_new; index < tracks_.size(); ++index) {
      tracks_[index].chain.reserve(kMaxFading);
    }
  }
  return &tracks_[track];
}

const Mixer::Track* Mixer::find_track(std::uint32_t track) const noexcept {
  return track < tracks_.size() ? &tracks_[track] : nullptr;
}

Mixer::Entry Mixer::start_entry(std::uint32_t action, double mix) const noexcept {
  Entry entry;
  entry.action = action;
  entry.loop = action != kNone && character_->action(action).loop != 0;
  entry.mix = std::isfinite(mix) && mix > 0.0 ? mix : 0.0;
  return entry;
}

void Mixer::push_entry(Track& track, const Entry& entry) noexcept {
  if (entry.mix <= 0.0) {
    // No crossfade: the new entry replaces everything at once.
    track.chain.clear();
    if (entry.action != kNone) {
      track.chain.push_back(entry);
    }
    return;
  }
  if (track.chain.empty()) {
    if (entry.action == kNone) {
      return;
    }
    // An empty track fades in from the tracks below it.
    track.chain.push_back(Entry{});
  }
  while (track.chain.size() >= kMaxFading) {
    track.chain.erase(track.chain.begin());
  }
  track.chain.push_back(entry);
}

bool Mixer::play(std::uint32_t track, std::uint32_t action, double mix) {
  if (character_ == nullptr || (action != kNone && action >= character_->action_count())) {
    return false;
  }
  Track* held = track_at(track);
  if (held == nullptr) {
    return false;
  }
  held->queue.clear();
  const std::uint32_t current = held->chain.empty() ? kNone : held->chain.back().action;
  const double seconds = mix < 0.0 ? mix_time(current, action) : mix;
  push_entry(*held, start_entry(action, seconds));
  return true;
}

bool Mixer::play(std::uint32_t track, std::string_view action, double mix) {
  if (character_ == nullptr) {
    return false;
  }
  const std::uint32_t index = action.empty() ? kNone : character_->find_action(action);
  if (!action.empty() && index == kNone) {
    return false;
  }
  return play(track, index, mix);
}

bool Mixer::queue(std::uint32_t track, std::uint32_t action, double mix) {
  if (character_ == nullptr || (action != kNone && action >= character_->action_count())) {
    return false;
  }
  Track* held = track_at(track);
  if (held == nullptr) {
    return false;
  }
  const bool empty = held->chain.empty() || held->chain.back().action == kNone;
  if (empty && held->queue.empty()) {
    // Nothing plays on the track: the action starts at once.
    const std::uint32_t current = held->chain.empty() ? kNone : held->chain.back().action;
    push_entry(*held, start_entry(action, mix < 0.0 ? mix_time(current, action) : mix));
    return true;
  }
  held->queue.push_back(Queued{action, mix});
  return true;
}

bool Mixer::queue(std::uint32_t track, std::string_view action, double mix) {
  if (character_ == nullptr) {
    return false;
  }
  const std::uint32_t index = action.empty() ? kNone : character_->find_action(action);
  if (!action.empty() && index == kNone) {
    return false;
  }
  return queue(track, index, mix);
}

void Mixer::clear_track(std::uint32_t track, double mix) noexcept {
  if (track >= tracks_.size()) {
    return;
  }
  Track& held = tracks_[track];
  held.queue.clear();
  if (held.chain.empty()) {
    return;
  }
  push_entry(held, start_entry(kNone, mix));
}

void Mixer::clear() noexcept {
  for (Track& track : tracks_) {
    track.chain.clear();
    track.queue.clear();
  }
  driven_ = false;
}

void Mixer::set_track_weight(std::uint32_t track, double weight) {
  if (Track* held = track_at(track)) {
    held->weight = std::isfinite(weight) ? std::clamp(weight, 0.0, 1.0) : 0.0;
  }
}

void Mixer::set_track_time_scale(std::uint32_t track, double scale) {
  if (Track* held = track_at(track)) {
    held->time_scale = std::isfinite(scale) ? scale : 0.0;
  }
}

void Mixer::set_track_additive(std::uint32_t track, bool additive) {
  if (Track* held = track_at(track)) {
    held->additive = additive;
  }
}

void Mixer::set_track_loop(std::uint32_t track, bool loop) noexcept {
  if (track < tracks_.size() && !tracks_[track].chain.empty()) {
    tracks_[track].chain.back().loop = loop;
  }
}

void Mixer::set_track_time(std::uint32_t track, double seconds) noexcept {
  if (track >= tracks_.size() || tracks_[track].chain.empty()) {
    return;
  }
  Entry& entry = tracks_[track].chain.back();
  if (entry.action != kNone && std::isfinite(seconds)) {
    entry.position = seconds * static_cast<double>(character_->action(entry.action).frame_rate);
  }
}

double Mixer::track_weight(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr ? held->weight : 1.0;
}

double Mixer::track_time_scale(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr ? held->time_scale : 1.0;
}

bool Mixer::track_additive(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr && held->additive;
}

bool Mixer::track_loop(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr && !held->chain.empty() && held->chain.back().loop;
}

std::uint32_t Mixer::track_action(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr && !held->chain.empty() ? held->chain.back().action : kNone;
}

double Mixer::track_frame(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr && !held->chain.empty() ? held->chain.back().position : 0.0;
}

double Mixer::track_time(std::uint32_t track) const noexcept {
  const std::uint32_t action = track_action(track);
  if (action == kNone) {
    return 0.0;
  }
  return track_frame(track) / static_cast<double>(character_->action(action).frame_rate);
}

std::uint32_t Mixer::track_queue_size(std::uint32_t track) const noexcept {
  const Track* held = find_track(track);
  return held != nullptr ? static_cast<std::uint32_t>(held->queue.size()) : 0;
}

// --- Time ---------------------------------------------------------------------------

void Mixer::step_entry(Entry& entry, double seconds) const noexcept {
  if (entry.action != kNone) {
    entry.position += seconds * static_cast<double>(character_->action(entry.action).frame_rate);
  }
  // A crossfade runs forward in time whichever way the track plays.
  entry.elapsed += std::fabs(seconds);
  // GAME-031: the event keys this step passes fire in advance_track, once every entry of the
  // track has stepped and the crossfade shares are known (mixer_events.cpp).
}

void Mixer::advance_track(Track& track, double seconds) noexcept {
  if (track.chain.empty()) {
    return;
  }
  const double step = seconds * track.time_scale;
  const double before = track.chain.back().position;
  // GAME-031: every entry's position before the step (the chain holds at most kMaxFading).
  double positions[kMaxFading] = {};
  for (std::size_t index = 0; index < track.chain.size(); ++index) {
    positions[index] = track.chain[index].position;
  }
  for (Entry& entry : track.chain) {
    step_entry(entry, step);
  }
  // GAME-031: the events the step passed (spec section 13).
  fire_chain_events(track, positions);

  // The queue: the next action starts where the current one ends, carrying the time
  // past the end into it.
  if (!track.queue.empty()) {
    const Entry& current = track.chain.back();
    double over_seconds = -1.0;
    if (current.action == kNone) {
      over_seconds = 0.0;
    } else if (step > 0.0) {
      const ActionRecord record = character_->action(current.action);
      const double duration = record.duration;
      const double rate = record.frame_rate;
      if (!(duration > 0.0)) {
        over_seconds = 0.0;
      } else if (!current.loop) {
        if (current.position >= duration) {
          over_seconds = (current.position - duration) / rate;
        }
      } else if (std::floor(before / duration) < std::floor(current.position / duration)) {
        over_seconds = (current.position - duration * std::floor(current.position / duration)) / rate;
      }
    }
    if (over_seconds >= 0.0) {
      const Queued next = track.queue.front();
      track.queue.erase(track.queue.begin());
      const double mix = next.mix < 0.0 ? mix_time(current.action, next.action) : next.mix;
      Entry entry = start_entry(next.action, mix);
      if (entry.action != kNone) {
        entry.position = over_seconds * static_cast<double>(character_->action(entry.action).frame_rate);
      }
      entry.elapsed = over_seconds;
      push_entry(track, entry);
      // GAME-031: the started action's events from its start to the carried-over position.
      fire_started_entry(track);
    }
  }

  // A finished crossfade drops what it faded from; a track faded to nothing is idle.
  if (track.chain.size() > 1) {
    const Entry& current = track.chain.back();
    if (current.mix <= 0.0 || current.elapsed >= current.mix) {
      track.chain.erase(track.chain.begin(), track.chain.end() - 1);
    }
  }
  if (track.chain.size() == 1 && track.chain.back().action == kNone) {
    track.chain.clear();
  }
}

void Mixer::advance(double seconds) noexcept {
  if (!std::isfinite(seconds)) {
    return;
  }
  for (Track& track : tracks_) {
    advance_track(track, seconds);
  }
}

// --- Driven mode --------------------------------------------------------------------

void Mixer::set_driven(std::span<const DrivenLayer> layers) {
  if (character_ == nullptr) {
    return;
  }
  driven_layers_.assign(layers.begin(), layers.end());
  driven_entries_.resize(driven_layers_.size());
  for (std::size_t index = 0; index < driven_layers_.size(); ++index) {
    const DrivenLayer& layer = driven_layers_[index];
    Entry& entry = driven_entries_[index];
    entry = Entry{};
    if (layer.action < character_->action_count() && std::isfinite(layer.time)) {
      const ActionRecord record = character_->action(layer.action);
      entry.action = layer.action;
      entry.loop = record.loop != 0;
      entry.position = layer.time * static_cast<double>(record.frame_rate);
    }
  }
  driven_ = true;
}

void Mixer::clear_driven() noexcept {
  driven_ = false;
}

bool Mixer::active() const noexcept {
  if (driven_) {
    return true;
  }
  for (const Track& track : tracks_) {
    for (const Entry& entry : track.chain) {
      if (entry.action != kNone) {
        return true;
      }
    }
  }
  return false;
}

// --- Posing -------------------------------------------------------------------------

std::uint32_t Mixer::slot_of(const TrackRecord& track) const noexcept {
  if (track.target_kind == kSkinTargetKind) {
    return skin_value_slot(*character_);  // GAME-032
  }
  // GAME-022: control values, pose weights and Path Follow progress blend as numbers.
  if (std::uint32_t local = 0; control_track_slot(*character_, track, local)) {
    return control_values_base(*character_) + local;
  }
  // GAME-035: a node's or slot's Draw Order, a step channel.
  if (track.channel == static_cast<std::uint32_t>(Channel::draw_order)) {
    const std::uint32_t entry = draw_order_entry_of(*character_, track);
    return entry == kNone ? kNone : draw_order_values_base(*character_) + entry;
  }
  // GAME-020: a constraint's Strength track blends like any number, after the slots' values.
  if (track.target_kind == kConstraintTargetKind) {
    return track.channel == kConstraintChannelStrength
               ? character_->node_count() * kNodeSlots + character_->slot_count() * kSlotSlots + track.target
               : kNone;
  }
  if (track.target_kind == static_cast<std::uint32_t>(TargetKind::node)) {
    // GAME-012: in_front orders triangles inside Live Mesh attachments; blended like a number.
    if (track.channel == static_cast<std::uint32_t>(Channel::in_front)) {
      return in_front_values_base(*character_) + track.target;
    }
    return track.channel < kNodeSlots ? track.target * kNodeSlots + track.channel : kNone;
  }
  if (track.channel == static_cast<std::uint32_t>(Channel::sequence_frame)) {
    return sequence_values_base(*character_) + track.target;  // GAME-033
  }
  const std::uint32_t first = static_cast<std::uint32_t>(Channel::attachment);
  if (track.channel < first || track.channel >= first + kSlotSlots) {
    return kNone;
  }
  return character_->node_count() * kNodeSlots + track.target * kSlotSlots + (track.channel - first);
}

bool Mixer::step_slot(std::uint32_t slot) const noexcept {
  if (slot == skin_value_slot(*character_)) {
    return true;  // GAME-032: Active Skin
  }
  const std::uint32_t node_slots = character_->node_count() * kNodeSlots;
  if (slot >= draw_order_values_base(*character_)) {
    return true;  // GAME-035: draw_order
  }
  if (slot >= in_front_values_base(*character_)) {
    return false;  // GAME-012: in_front is a number
  }
  if (slot >= sequence_values_base(*character_)) {
    return true;  // GAME-033: sequence_frame
  }
  if (slot < node_slots || slot >= node_slots + character_->slot_count() * kSlotSlots) {  // GAME-020
    return false;
  }
  const std::uint32_t channel = (slot - node_slots) % kSlotSlots;
  return channel == 0 || channel == kSlotSlots - 1;  // attachment, visible
}

bool Mixer::additive_slot(std::uint32_t slot) const noexcept {
  // Additive layers move the node values: translate and rotate add, scale and stretch multiply
  // (owner decision D12, as Vecto's Additive layers compose Scale).
  return slot < character_->node_count() * kNodeSlots;
}

double Mixer::read_value(const Instance& instance, std::uint32_t slot) const noexcept {
  if (slot == skin_value_slot(*character_)) {
    return instance.skin_track_;  // GAME-032
  }
  const std::uint32_t node_slots = character_->node_count() * kNodeSlots;
  if (const std::uint32_t base = draw_order_values_base(*character_); slot >= base) {
    return instance.draw_order_.value(slot - base);  // GAME-035
  }
  if (const std::uint32_t base = control_values_base(*character_); slot >= base) {
    return read_control_slot(*character_, instance.control_state_, slot - base);  // GAME-022
  }
  if (const std::uint32_t base = in_front_values_base(*character_); slot >= base) {
    return instance.mesh_order_.in_front(slot - base);  // GAME-012
  }
  if (const std::uint32_t base = sequence_values_base(*character_); slot >= base) {
    return instance.slots_[slot - base].sequence_frame;  // GAME-033
  }
  // GAME-020: constraint Strength.
  const std::uint32_t strength_slots = node_slots + character_->slot_count() * kSlotSlots;
  if (slot >= strength_slots) {
    return instance.constraint_state_.strength[slot - strength_slots];
  }
  if (slot < node_slots) {
    const auto& node = instance.nodes_[slot / kNodeSlots];
    switch (slot % kNodeSlots) {
      case 0:
        return node.translate_x;
      case 1:
        return node.translate_y;
      case 2:
        return node.rotate;
      case 3:
        return node.scale_x;
      case 4:
        return node.scale_y;
      default:
        return node.stretch;
    }
  }
  const auto& held = instance.slots_[(slot - node_slots) / kSlotSlots];
  const std::uint32_t channel = (slot - node_slots) % kSlotSlots;
  if (channel == 0) {
    return held.attachment == kNone ? -1.0 : static_cast<double>(held.attachment);
  }
  if (channel == kSlotSlots - 1) {
    return held.visible ? 1.0 : 0.0;
  }
  return held.color[channel - 1];
}

void Mixer::write_value(Instance& instance, std::uint32_t slot, double value) const noexcept {
  if (slot == skin_value_slot(*character_)) {
    instance.skin_track_ = value;  // GAME-032
    return;
  }
  const std::uint32_t node_slots = character_->node_count() * kNodeSlots;
  if (const std::uint32_t base = draw_order_values_base(*character_); slot >= base) {
    instance.draw_order_.set(slot - base, value);  // GAME-035
    return;
  }
  if (const std::uint32_t base = control_values_base(*character_); slot >= base) {
    write_control_slot(*character_, instance.control_state_, slot - base, value);  // GAME-022
    return;
  }
  if (const std::uint32_t base = in_front_values_base(*character_); slot >= base) {
    instance.mesh_order_.set_in_front(slot - base, value);  // GAME-012
    return;
  }
  if (const std::uint32_t base = sequence_values_base(*character_); slot >= base) {
    instance.slots_[slot - base].sequence_frame = value;  // GAME-033
    return;
  }
  // GAME-020: constraint Strength.
  const std::uint32_t strength_slots = node_slots + character_->slot_count() * kSlotSlots;
  if (slot >= strength_slots) {
    instance.constraint_state_.strength[slot - strength_slots] = value;
    return;
  }
  if (slot < node_slots) {
    auto& node = instance.nodes_[slot / kNodeSlots];
    switch (slot % kNodeSlots) {
      case 0:
        node.translate_x = value;
        break;
      case 1:
        node.translate_y = value;
        break;
      case 2:
        node.rotate = value;
        break;
      case 3:
        node.scale_x = value;
        break;
      case 4:
        node.scale_y = value;
        break;
      default:
        node.stretch = value;
        break;
    }
    return;
  }
  auto& held = instance.slots_[(slot - node_slots) / kSlotSlots];
  const std::uint32_t channel = (slot - node_slots) % kSlotSlots;
  if (channel == 0) {
    held.attachment = value < 0.0 ? kNone : static_cast<std::uint32_t>(value);
  } else if (channel == kSlotSlots - 1) {
    held.visible = value >= 0.5;
  } else {
    held.color[channel - 1] = value;
  }
}

void Mixer::apply_layer(Instance& instance, std::span<const Entry> chain, double weight, bool additive) noexcept {
  const auto next_stamp = [this]() noexcept {
    if (++stamp_ == 0) {
      std::fill(touched_mark_.begin(), touched_mark_.end(), 0u);
      std::fill(sample_mark_.begin(), sample_mark_.end(), 0u);
      stamp_ = 1;
    }
    return stamp_;
  };
  const auto usable = [&](std::uint32_t slot) noexcept {
    return slot != kNone && (!additive || additive_slot(slot));
  };
  // D12: on an additive layer scale_x, scale_y and stretch are ratios to the reference (1 adds nothing).
  const auto multiplied = [&](std::uint32_t slot) noexcept {
    return additive && slot % kNodeSlots >= 3;
  };

  // The values any entry of the layer moves, and what lies under them.
  const std::uint32_t layer = next_stamp();
  touched_.clear();
  for (const Entry& entry : chain) {
    if (entry.action == kNone) {
      continue;
    }
    const ActionRecord action = character_->action(entry.action);
    for (std::uint32_t index = action.first_track; index < action.first_track + action.track_count; ++index) {
      const std::uint32_t slot = slot_of(character_->track(index));
      if (usable(slot) && touched_mark_[slot] != layer) {
        touched_mark_[slot] = layer;
        touched_.push_back(slot);
        base_[slot] = read_value(instance, slot);
      }
    }
  }
  if (touched_.empty()) {
    return;
  }

  // Oldest entry first at full weight; each newer entry crossfades over what came
  // before it. An entry without a value contributes what lies under the layer (0 for
  // an additive layer, 1 for its scale and stretch ratios).
  for (std::size_t position = 0; position < chain.size(); ++position) {
    const Entry& entry = chain[position];
    const double blend = position == 0 || entry.mix <= 0.0 ? 1.0 : smoothstep(entry.elapsed / entry.mix);
    const std::uint32_t mark = next_stamp();
    if (entry.action != kNone) {
      ActionRecord action = character_->action(entry.action);
      action.loop = entry.loop ? 1u : 0u;
      const double frame = action_frame(action, entry.position);
      for (std::uint32_t index = action.first_track; index < action.first_track + action.track_count; ++index) {
        const TrackRecord track = character_->track(index);
        const std::uint32_t slot = slot_of(track);
        if (!usable(slot)) {
          continue;
        }
        double value = sample_track(*character_, track, frame);
        if (multiplied(slot)) {
          const double reference = static_cast<double>(character_->key(track.first_key).value);
          value = reference != 0.0 ? value / reference : 1.0;  // a reference of 0 adds nothing
        } else if (additive) {
          value -= static_cast<double>(character_->key(track.first_key).value);
        }
        sample_[slot] = value;
        sample_mark_[slot] = mark;
      }
    }
    for (const std::uint32_t slot : touched_) {
      const double nothing = multiplied(slot) ? 1.0 : 0.0;
      const double own = sample_mark_[slot] == mark ? sample_[slot] : (additive ? nothing : base_[slot]);
      if (position == 0) {
        value_[slot] = own;
      } else if (step_slot(slot)) {
        if (blend >= 0.5) {
          value_[slot] = own;
        }
      } else {
        value_[slot] = (1.0 - blend) * value_[slot] + blend * own;
      }
    }
  }

  // The layer over what lies under it, by the track's weight.
  for (const std::uint32_t slot : touched_) {
    if (multiplied(slot)) {
      write_value(instance, slot, base_[slot] * (1.0 + weight * (value_[slot] - 1.0)));
    } else if (additive) {
      write_value(instance, slot, base_[slot] + weight * value_[slot]);
    } else if (weight >= 1.0) {
      write_value(instance, slot, value_[slot]);
    } else if (step_slot(slot)) {
      if (weight >= 0.5) {
        write_value(instance, slot, value_[slot]);
      }
    } else {
      write_value(instance, slot, (1.0 - weight) * base_[slot] + weight * value_[slot]);
    }
  }
}

void Mixer::apply(Instance& instance) noexcept {
  if (character_ == nullptr) {
    return;
  }
  if (driven_) {
    for (std::size_t index = 0; index < driven_layers_.size(); ++index) {
      const DrivenLayer& layer = driven_layers_[index];
      const Entry& entry = driven_entries_[index];
      if (entry.action == kNone || !(layer.weight > 0.0)) {
        continue;
      }
      apply_layer(instance, std::span<const Entry>(&entry, 1), std::min(layer.weight, 1.0), layer.additive);
    }
    return;
  }
  for (const Track& track : tracks_) {
    if (track.chain.empty() || !(track.weight > 0.0)) {
      continue;
    }
    apply_layer(instance, track.chain, track.weight, track.additive);
  }
}

}  // namespace vecto_runtime
