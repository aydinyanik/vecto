// Firing event keys (runtime/spec/format.md section 13). Positions are action frames, unbounded,
// as the mixer and Instance keep them; a looping action repeats its keys every `duration` frames.

#include "vecto_runtime/events.hpp"

#include <cmath>

namespace vecto_runtime {

namespace {

// Pushes one key with its payload resolved. False once the buffer is full (the dropped event
// marks the overflow).
bool push_key(const Character& character, std::uint32_t action, std::uint32_t index, std::uint32_t track,
              double weight, EventBuffer& out) noexcept {
  if (out.full()) {
    out.push(FiredEvent{});  // marks the overflow; nothing is stored
    return false;
  }
  const EventKeyRecord key = character.event_key(index);
  const EventRecord event = character.event(key.event);
  FiredEvent fired;
  fired.event = key.event;
  fired.key = index;
  fired.action = action;
  fired.track = track;
  fired.frame = key.frame;
  fired.weight = weight;
  fired.integer = (key.flags & kEventKeyInteger) != 0 ? key.integer : event.integer;
  fired.number = (key.flags & kEventKeyNumber) != 0 ? key.number : event.number;
  fired.text = (key.flags & kEventKeyText) != 0 ? key.text : event.text;
  out.push(fired);
  return true;
}

}  // namespace

void fire_events(const Character& character, std::uint32_t action, double from, double to, bool loop,
                 std::uint32_t track, double weight, double threshold, EventBuffer& out) noexcept {
  if (action >= character.action_count() || !std::isfinite(from) || !std::isfinite(to) || from == to) {
    return;
  }
  if (!(weight > 0.0) || weight < threshold) {
    return;
  }
  const ActionRecord record = character.action(action);
  const std::uint32_t first = record.first_event_key;
  const std::uint32_t count = record.event_key_count;
  if (count == 0) {
    return;
  }
  const double duration = record.duration;
  const bool forward = to > from;

  if (loop && duration > 0.0) {
    // Every cycle the step touches, and the one before it for a key at the very end of a cycle.
    const double first_cycle = std::floor(std::fmin(from, to) / duration) - 1.0;
    const double last_cycle = std::floor(std::fmax(from, to) / duration);
    for (double step = 0.0; step <= last_cycle - first_cycle; step += 1.0) {
      const double cycle = forward ? first_cycle + step : last_cycle - step;
      for (std::uint32_t n = 0; n < count; ++n) {
        const std::uint32_t index = forward ? first + n : first + count - 1 - n;
        const double at = cycle * duration + static_cast<double>(character.event_key(index).frame);
        const bool passed = forward ? (from <= at && at < to) : (to < at && at <= from);
        if (passed && !push_key(character, action, index, track, weight, out)) {
          return;
        }
      }
    }
    return;
  }

  // A one-shot (or a zero duration): the keys fire once on the way; the end key fires on reaching
  // the end going forward, the start key on reaching the start going backward.
  for (std::uint32_t n = 0; n < count; ++n) {
    const std::uint32_t index = forward ? first + n : first + count - 1 - n;
    const double at = character.event_key(index).frame;
    const bool passed = forward ? ((from <= at && at < to) || (at == duration && from < at && at <= to))
                                : ((to < at && at <= from) || (at == 0.0 && to <= at && at < from));
    if (passed && !push_key(character, action, index, track, weight, out)) {
      return;
    }
  }
}

std::string_view event_name(const Character& character, const FiredEvent& fired) noexcept {
  if (fired.event >= character.event_count()) {
    return {};
  }
  return character.string(character.event(fired.event).name);
}

std::string_view event_text(const Character& character, const FiredEvent& fired) noexcept {
  return character.string(fired.text);
}

}  // namespace vecto_runtime
