// GAME-035: Draw Order (runtime/spec/format.md, section 24): DORD validation and the slot
// order of a pose. The rule itself is runtime/solver's part_draw_order, which Vecto's canvas
// uses as well, so both draw the same slots in the same order.

#include "vecto_runtime/draw_order.hpp"

#include "validate.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <string>

namespace vecto_runtime {

namespace {

bool fail(LoadStatus& status, std::string message) {
  status.error = LoadError::invalid_data;
  status.message = std::move(message);
  return false;
}

bool whole_draw_order(float value) noexcept {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return std::isfinite(value) && value == std::floor(value) && value >= -static_cast<float>(kMaximumDrawOrder) &&
         value <= static_cast<float>(kMaximumDrawOrder) && bits != 0x80000000u;  // no -0
}

bool validate_entries(const Character& character, LoadStatus& status) {
  const std::uint32_t slots = character.slot_count();
  std::vector<std::uint8_t> node_seen(character.node_count(), 0);
  std::vector<std::uint8_t> slot_seen(slots, 0);
  for (std::uint32_t index = 0; index < character.draw_order_count(); ++index) {
    const DrawOrderRecord entry = character.draw_order(index);
    const std::string where = "DORD entry " + std::to_string(index);
    if (entry.offset < -kMaximumDrawOrder || entry.offset > kMaximumDrawOrder) {
      return fail(status, where + ": offset must lie in [-99, 99]");
    }
    if (entry.slot_count == 0 || entry.first_slot >= slots || entry.slot_count > slots - entry.first_slot) {
      return fail(status, where + ": the block must be one or more slots of the file");
    }
    if (entry.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      if (entry.target >= slots || entry.first_slot != entry.target || entry.slot_count != 1) {
        return fail(status, where + ": a slot's block is the slot itself");
      }
      if (slot_seen[entry.target]++ != 0) {
        return fail(status, where + ": two entries name the same slot");
      }
    } else if (entry.target_kind == static_cast<std::uint32_t>(TargetKind::node)) {
      if (entry.target >= character.node_count()) {
        return fail(status, where + ": target is not a valid node index");
      }
      if (node_seen[entry.target]++ != 0) {
        return fail(status, where + ": two entries name the same node");
      }
      std::uint32_t below = 0;
      for (std::uint32_t slot = 0; slot < slots; ++slot) {
        if (!slot_below(character, slot, entry.target)) {
          continue;
        }
        if (slot < entry.first_slot || slot >= entry.first_slot + entry.slot_count) {
          return fail(status, where + ": a node's block holds exactly the slots at or below the node");
        }
        ++below;
      }
      if (below != entry.slot_count) {
        return fail(status, where + ": a node's block holds exactly the slots at or below the node");
      }
    } else {
      return fail(status, where + ": target_kind must be node or slot");
    }
    if (index > 0) {
      const DrawOrderRecord previous = character.draw_order(index - 1);
      if (entry.first_slot < previous.first_slot ||
          (entry.first_slot == previous.first_slot && entry.slot_count > previous.slot_count)) {
        return fail(status, where + ": entries are ordered by first_slot, then by slot_count from largest");
      }
    }
  }
  return true;
}

bool validate_tracks(const Character& character, LoadStatus& status, std::uint32_t& tracks) {
  for (std::uint32_t action_index = 0; action_index < character.action_count(); ++action_index) {
    const ActionRecord action = character.action(action_index);
    for (std::uint32_t index = action.first_track; index < action.first_track + action.track_count; ++index) {
      const TrackRecord track = character.track(index);
      if (track.channel != static_cast<std::uint32_t>(Channel::draw_order) ||
          (track.target_kind != static_cast<std::uint32_t>(TargetKind::node) &&
           track.target_kind != static_cast<std::uint32_t>(TargetKind::slot))) {
        continue;
      }
      ++tracks;
      const std::string where = "action " + std::to_string(action_index) + " track " +
                                std::to_string(index - action.first_track);
      bool found = false;
      for (std::uint32_t entry = 0; entry < character.draw_order_count() && !found; ++entry) {
        const DrawOrderRecord record = character.draw_order(entry);
        found = record.target_kind == track.target_kind && record.target == track.target;
      }
      if (!found) {
        return fail(status, where + ": a draw_order track needs a DORD entry for its target");
      }
      for (std::uint32_t key = track.first_key; key < track.first_key + track.key_count; ++key) {
        if (!whole_draw_order(character.key(key).value)) {
          return fail(status, where + ": draw_order keys hold whole numbers from -99 to 99");
        }
      }
    }
  }
  return true;
}

}  // namespace

bool slot_below(const Character& character, std::uint32_t slot, std::uint32_t node) noexcept {
  // Parents come before their children (section 6.3), so the walk ends.
  for (std::uint32_t at = character.slot(slot).node; at != kNone; at = character.node(at).parent) {
    if (at == node) {
      return true;
    }
  }
  return false;
}

bool validate_draw_order(const Character& character, LoadStatus& status) {
  std::uint32_t tracks = 0;
  if (!validate_entries(character, status) || !validate_tracks(character, status, tracks)) {
    return false;
  }
  if ((character.draw_order_count() > 0 || tracks > 0) &&
      (character.required_features() & feature::draw_order) == 0) {
    return fail(status, "the file uses feature draw_order but does not list it in required_features");
  }
  return true;
}

void DrawOrder::reset(const Character& character) {
  const std::uint32_t count = character.draw_order_count();
  rest_.assign(count, 0.0);
  values_.assign(count, 0.0);
  moves_.assign(count, vecto::core::PartDrawOrderMove{});
  node_entry_.assign(count > 0 ? character.node_count() : 0, kNone);
  slot_entry_.assign(count > 0 ? character.slot_count() : 0, kNone);
  for (std::uint32_t index = 0; index < count; ++index) {
    const DrawOrderRecord record = character.draw_order(index);
    rest_[index] = record.offset;
    moves_[index] = vecto::core::PartDrawOrderMove{record.first_slot, record.slot_count, record.offset};
    auto& lookup = record.target_kind == static_cast<std::uint32_t>(TargetKind::node) ? node_entry_ : slot_entry_;
    lookup[record.target] = index;
  }
  order_.resize(character.slot_count());
  std::iota(order_.begin(), order_.end(), 0u);
  scratch_.resize(character.slot_count());
  values_ = rest_;
}

void DrawOrder::begin_pose() noexcept {
  std::copy(rest_.begin(), rest_.end(), values_.begin());
}

std::uint32_t DrawOrder::entry(TargetKind kind, std::uint32_t target) const noexcept {
  const auto& lookup = kind == TargetKind::node ? node_entry_ : slot_entry_;
  return target < lookup.size() ? lookup[target] : kNone;
}

void DrawOrder::set(std::uint32_t entry, double value) noexcept {
  if (entry < values_.size()) {
    values_[entry] = value;
  }
}

double DrawOrder::value(std::uint32_t entry) const noexcept {
  return entry < values_.size() ? values_[entry] : 0.0;
}

void DrawOrder::resolve() noexcept {
  std::iota(order_.begin(), order_.end(), 0u);
  if (values_.empty()) {
    return;
  }
  constexpr double kLimit = kMaximumDrawOrder;
  for (std::size_t index = 0; index < values_.size(); ++index) {
    const double value = std::isfinite(values_[index]) ? std::clamp(std::round(values_[index]), -kLimit, kLimit) : 0.0;
    moves_[index].offset = static_cast<std::int32_t>(value);
  }
  vecto::core::part_draw_order(moves_, order_, scratch_);
}

}  // namespace vecto_runtime
