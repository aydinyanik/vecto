// GAME-070: the mixer (tracks, queues, crossfades, driven mode) and draining fired events.

#include "c_api_internal.hpp"

#include "vecto_runtime/events.hpp"

#include <cmath>

namespace {

using vecto_runtime::kNone;
using vecto_runtime::Mixer;

bool is_finite(double value) noexcept {
  return std::isfinite(value);
}

// An action index or VRT_NONE.
bool action_or_none(const vrt_instance& instance, std::uint32_t action) noexcept {
  return action == VRT_NONE || action < instance.owner->core.action_count();
}

// A mix time: VRT_TABLE_MIX or a finite time of 0 or more.
bool mix_time(double mix) noexcept {
  return mix == VRT_TABLE_MIX || (is_finite(mix) && mix >= 0.0);
}

}  // namespace

extern "C" {

vrt_result VRT_CALL vrt_mixer_play(vrt_instance* instance, uint32_t track, uint32_t action, double mix) {
  constexpr const char* kFunction = "vrt_mixer_play";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(track, VRT_MAX_TRACKS, kFunction, "track");
  VRT_REQUIRE(action_or_none(*instance, action), kFunction, "action index out of range");
  VRT_REQUIRE(mix_time(mix), kFunction, "mix must be VRT_TABLE_MIX or a time of 0 or more");
  VRT_REQUIRE(instance->core.mixer().play(track, action, mix), kFunction, "the mixer refused the action");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_queue(vrt_instance* instance, uint32_t track, uint32_t action, double mix) {
  constexpr const char* kFunction = "vrt_mixer_queue";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(track, VRT_MAX_TRACKS, kFunction, "track");
  VRT_REQUIRE_INDEX(action, instance->owner->core.action_count(), kFunction, "action");
  VRT_REQUIRE(mix_time(mix), kFunction, "mix must be VRT_TABLE_MIX or a time of 0 or more");
  VRT_REQUIRE(instance->core.mixer().queue(track, action, mix), kFunction, "the mixer refused the action");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_clear_track(vrt_instance* instance, uint32_t track, double mix) {
  constexpr const char* kFunction = "vrt_mixer_clear_track";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(track, VRT_MAX_TRACKS, kFunction, "track");
  VRT_REQUIRE(is_finite(mix) && mix >= 0.0, kFunction, "mix must be a time of 0 or more");
  instance->core.mixer().clear_track(track, mix);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_clear(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_mixer_clear", "instance is NULL");
  instance->core.mixer().clear();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_set_track(vrt_instance* instance, uint32_t track, uint32_t setting, double value) {
  constexpr const char* kFunction = "vrt_mixer_set_track";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(track, VRT_MAX_TRACKS, kFunction, "track");
  VRT_REQUIRE(is_finite(value), kFunction, "value is not finite");
  Mixer& mixer = instance->core.mixer();
  switch (setting) {
    case VRT_TRACK_WEIGHT:
      mixer.set_track_weight(track, value);
      return VRT_OK;
    case VRT_TRACK_TIME_SCALE:
      mixer.set_track_time_scale(track, value);
      return VRT_OK;
    case VRT_TRACK_ADDITIVE:
      mixer.set_track_additive(track, value != 0.0);
      return VRT_OK;
    case VRT_TRACK_LOOP:
      mixer.set_track_loop(track, value != 0.0);
      return VRT_OK;
    case VRT_TRACK_TIME:
      mixer.set_track_time(track, value);
      return VRT_OK;
    default:
      return vrt_detail::fail(VRT_ERROR_INVALID_ARGUMENT, kFunction, "unknown setting");
  }
}

vrt_result VRT_CALL vrt_mixer_get_track(const vrt_instance* instance, uint32_t track, vrt_track_info* out) {
  constexpr const char* kFunction = "vrt_mixer_get_track";
  VRT_REQUIRE(instance != nullptr && out != nullptr, kFunction, "instance or out is NULL");
  VRT_REQUIRE_INDEX(track, VRT_MAX_TRACKS, kFunction, "track");
  const Mixer& mixer = instance->core.mixer();
  vrt_track_info value{};
  value.action = mixer.track_action(track);
  value.queue_size = mixer.track_queue_size(track);
  value.additive = mixer.track_additive(track) ? 1 : 0;
  value.loop = mixer.track_loop(track) ? 1 : 0;
  value.weight = mixer.track_weight(track);
  value.time_scale = mixer.track_time_scale(track);
  value.time = mixer.track_time(track);
  value.frame = mixer.track_frame(track);
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_set_default_mix(vrt_instance* instance, double seconds) {
  VRT_REQUIRE(instance != nullptr, "vrt_mixer_set_default_mix", "instance is NULL");
  VRT_REQUIRE(is_finite(seconds) && seconds >= 0.0, "vrt_mixer_set_default_mix", "seconds must be 0 or more");
  instance->core.mixer().set_default_mix(seconds);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_get_default_mix(const vrt_instance* instance, double* seconds) {
  VRT_REQUIRE(instance != nullptr && seconds != nullptr, "vrt_mixer_get_default_mix",
              "instance or seconds is NULL");
  *seconds = instance->core.mixer().default_mix();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_set_mix(vrt_instance* instance, uint32_t from, uint32_t to, double seconds) {
  constexpr const char* kFunction = "vrt_mixer_set_mix";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE(action_or_none(*instance, from) && action_or_none(*instance, to), kFunction,
              "action index out of range");
  VRT_REQUIRE(is_finite(seconds), kFunction, "seconds is not finite");
  instance->core.mixer().set_mix(from, to, seconds);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_get_mix(const vrt_instance* instance, uint32_t from, uint32_t to, double* seconds) {
  constexpr const char* kFunction = "vrt_mixer_get_mix";
  VRT_REQUIRE(instance != nullptr && seconds != nullptr, kFunction, "instance or seconds is NULL");
  VRT_REQUIRE(action_or_none(*instance, from) && action_or_none(*instance, to), kFunction,
              "action index out of range");
  *seconds = instance->core.mixer().mix_time(from, to);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_set_driven(vrt_instance* instance, const vrt_driven_layer* layers, uint32_t count) {
  constexpr const char* kFunction = "vrt_mixer_set_driven";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE(layers != nullptr || count == 0, kFunction, "layers is NULL");
  for (std::uint32_t index = 0; index < count; ++index) {
    VRT_REQUIRE(action_or_none(*instance, layers[index].action), kFunction, "a layer's action is out of range");
    VRT_REQUIRE(is_finite(layers[index].time) && is_finite(layers[index].weight), kFunction,
                "a layer's time or weight is not finite");
  }
  // resize() keeps the capacity: no allocation once the largest count was seen.
  instance->driven.resize(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    vecto_runtime::DrivenLayer& layer = instance->driven[index];
    layer.action = layers[index].action;
    layer.time = layers[index].time;
    layer.weight = layers[index].weight;
    layer.additive = layers[index].additive != 0;
  }
  instance->core.mixer().set_driven(instance->driven);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_clear_driven(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_mixer_clear_driven", "instance is NULL");
  instance->core.mixer().clear_driven();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_get_state(const vrt_instance* instance, int32_t* active, int32_t* driven) {
  VRT_REQUIRE(instance != nullptr && active != nullptr && driven != nullptr, "vrt_mixer_get_state",
              "instance, active or driven is NULL");
  *active = instance->core.mixer().active() ? 1 : 0;
  *driven = instance->core.mixer().driven() ? 1 : 0;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_set_event_threshold(vrt_instance* instance, double threshold) {
  VRT_REQUIRE(instance != nullptr, "vrt_mixer_set_event_threshold", "instance is NULL");
  VRT_REQUIRE(is_finite(threshold), "vrt_mixer_set_event_threshold", "threshold is not finite");
  instance->core.mixer().set_event_threshold(threshold);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_mixer_get_event_threshold(const vrt_instance* instance, double* threshold) {
  VRT_REQUIRE(instance != nullptr && threshold != nullptr, "vrt_mixer_get_event_threshold",
              "instance or threshold is NULL");
  *threshold = instance->core.mixer().event_threshold();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_drain_events(vrt_instance* instance, vrt_event* out, uint32_t capacity,
                                              uint32_t* count, int32_t* overflowed) {
  constexpr const char* kFunction = "vrt_instance_drain_events";
  VRT_REQUIRE(instance != nullptr && count != nullptr, kFunction, "instance or count is NULL");
  VRT_REQUIRE(out != nullptr || capacity == 0, kFunction, "out is NULL");
  vecto_runtime::EventBuffer& buffer = instance->core.events();
  const auto fired = buffer.events();
  const auto needed = static_cast<std::uint32_t>(fired.size());
  if (needed > capacity) {
    *count = needed;
    return vrt_detail::fail(VRT_ERROR_BUFFER_TOO_SMALL, kFunction, "capacity is below the fired event count");
  }
  const vecto_runtime::Character& character = instance->owner->core;
  for (std::uint32_t index = 0; index < needed; ++index) {
    const vecto_runtime::FiredEvent& event = fired[index];
    vrt_event& target = out[index];
    target.event = event.event;
    target.key = event.key;
    target.action = event.action;
    target.track = event.track == kNone ? VRT_NONE : event.track;
    target.frame = event.frame;
    target.weight = event.weight;
    target.integer = event.integer;
    target.number = event.number;
    target.name = vrt_detail::string_of(vecto_runtime::event_name(character, event));
    target.text = vrt_detail::string_of(vecto_runtime::event_text(character, event));
  }
  if (overflowed != nullptr) {
    *overflowed = buffer.overflowed() ? 1 : 0;
  }
  *count = needed;
  buffer.clear();
  return VRT_OK;
}

}  // extern "C"
