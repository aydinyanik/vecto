#pragma once

// Firing event keys during playback (GAME-031, runtime/spec/format.md section 13). When an
// action's play position passes the frame of one of its event keys, the event fires once into
// the instance's EventBuffer; the engine binding drains it after advancing. Seeks fire nothing.
//
// Allocation: the buffer's storage is reserved once when the instance is made; firing and
// draining never allocate.

#include "vecto_runtime/character.hpp"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace vecto_runtime {

// One fired event with its payload resolved: the key's overrides, else the event's defaults.
struct FiredEvent {
  std::uint32_t event = kNone;   // index into the character's events
  std::uint32_t key = kNone;     // index into the character's event keys
  std::uint32_t action = kNone;  // the action whose key fired
  std::uint32_t track = kNone;   // mixer track, or kNone for Instance::set_action's action
  double frame = 0;              // the key's action-local frame
  double weight = 1;             // the entry's weight when it fired (section 13.3)
  std::int32_t integer = 0;
  float number = 0;
  std::uint32_t text = kNone;    // string index (Character::string)
};

// Events fired since the last clear(), in firing order. Holds at most kEventCapacity; an event
// that does not fit is dropped and overflowed() turns true until the next clear().
class EventBuffer final {
 public:
  static constexpr std::uint32_t kEventCapacity = 256;

  EventBuffer() {
    events_.reserve(kEventCapacity);
  }

  std::span<const FiredEvent> events() const noexcept {
    return events_;
  }
  bool overflowed() const noexcept {
    return overflowed_;
  }
  bool full() const noexcept {
    return events_.size() >= kEventCapacity;
  }
  void clear() noexcept {
    events_.clear();
    overflowed_ = false;
  }
  void push(const FiredEvent& event) noexcept {
    if (full()) {
      overflowed_ = true;
      return;
    }
    events_.push_back(event);  // within the reserved capacity: no allocation
  }

 private:
  std::vector<FiredEvent> events_;
  bool overflowed_ = false;
};

// Fires the event keys of `action` that a play position moving from `from` to `to` (action
// frames, unbounded, as the mixer and Instance keep them) passes, by the rules of section 13.1,
// into `out`, in the order playback passes them. `loop` wraps the position like sampling does.
// Nothing fires when `weight` is below `threshold` or not above 0, or when from == to.
void fire_events(const Character& character, std::uint32_t action, double from, double to, bool loop,
                 std::uint32_t track, double weight, double threshold, EventBuffer& out) noexcept;

// The event's name and the fired payload's text.
std::string_view event_name(const Character& character, const FiredEvent& fired) noexcept;
std::string_view event_text(const Character& character, const FiredEvent& fired) noexcept;

}  // namespace vecto_runtime
