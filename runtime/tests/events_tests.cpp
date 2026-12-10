// GAME-031: firing event keys (runtime/spec/format.md section 13) on the sample character
// runtime/samples/cutout_minimal.vchar.json: walk (24 fps, 24 frames, loops) has "footstep" keys
// at frame 0 (defaults: integer 0, number 1, text "left") and frame 12 (integer 1, text "right");
// idle (12 fps, 12 frames, one-shot) has none.

#include "check.hpp"
#include "vecto_runtime/events.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

// The frames of the fired events, in firing order; drains the buffer.
std::vector<double> drained(EventBuffer& buffer) {
  std::vector<double> frames;
  for (const FiredEvent& fired : buffer.events()) {
    frames.push_back(fired.frame);
  }
  buffer.clear();
  return frames;
}

// Single action: once per pass, across the loop boundary, several cycles in one step, payloads.
void loop_boundary(const Character& character) {
  Instance instance(character);
  VR_CHECK(instance.set_action("walk"));
  instance.advance(0.4);  // frames 0 -> 9.6: the key at the start fires
  {
    const auto events = instance.events().events();
    VR_CHECK(events.size() == 1);
    VR_CHECK(event_name(character, events[0]) == "footstep");
    VR_CHECK(events[0].integer == 0 && events[0].number == 1.0f && event_text(character, events[0]) == "left");
    VR_CHECK(events[0].track == kNone && events[0].weight == 1.0);
  }
  instance.events().clear();
  instance.advance(0.4);  // 9.6 -> 19.2
  {
    const auto events = instance.events().events();
    VR_CHECK(events.size() == 1 && events[0].frame == 12.0);
    VR_CHECK(events[0].integer == 1 && events[0].number == 1.0f && event_text(character, events[0]) == "right");
  }
  instance.events().clear();
  instance.advance(0.4);  // 19.2 -> 28.8: across the loop boundary
  VR_CHECK(drained(instance.events()) == std::vector<double>{0.0});
  instance.advance(2.0);  // 28.8 -> 76.8: two more cycles, in order
  VR_CHECK((drained(instance.events()) == std::vector<double>{12.0, 0.0, 12.0, 0.0}));
  instance.advance(0.0);
  VR_CHECK(instance.events().events().empty());
}

// Mixer track: loop boundary, no firing on a seek, backward play and the time scale.
void mixer_track(const Character& character) {
  Instance instance(character);
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "walk", 0.0));
  mixer.advance(0.75);  // 0 -> 18
  VR_CHECK(!instance.events().events().empty() && instance.events().events()[0].track == 0);
  VR_CHECK((drained(instance.events()) == std::vector<double>{0.0, 12.0}));
  mixer.advance(0.5);  // 18 -> 30
  VR_CHECK(drained(instance.events()) == std::vector<double>{0.0});

  // A seek fires nothing; normal advance then fires from the new position on.
  mixer.set_track_time(0, 0.6);  // frame 14.4
  VR_CHECK(instance.events().events().empty());
  mixer.set_track_time(0, 0.5);  // frame 12 exactly: the key there fires on the next advance
  mixer.advance(0.1);
  VR_CHECK(drained(instance.events()) == std::vector<double>{12.0});

  // Backward: keys fire when the position passes them going down, in reverse order.
  mixer.set_track_time(0, 0.6);  // 14.4
  mixer.set_track_time_scale(0, -1.0);
  mixer.advance(0.25);  // 14.4 -> 8.4
  VR_CHECK(drained(instance.events()) == std::vector<double>{12.0});
  mixer.advance(0.5);  // 8.4 -> -3.6: passes frame 0
  VR_CHECK(drained(instance.events()) == std::vector<double>{0.0});
  mixer.advance(0.75);  // -3.6 -> -21.6: passes -12 (frame 12 of the cycle before)
  VR_CHECK(drained(instance.events()) == std::vector<double>{12.0});
}

// Crossfade: both sides fire while their weight is at or above the threshold.
void crossfade_threshold(const Character& character) {
  for (const double threshold : {0.5, 0.7, 0.0}) {
    Instance instance(character);
    Mixer& mixer = instance.mixer();
    VR_CHECK(mixer.event_threshold() == 0.5);
    mixer.set_event_threshold(threshold);
    VR_CHECK(mixer.play(0, "walk", 0.0));
    mixer.advance(0.25);  // walk 0 -> 6: the start key
    instance.events().clear();
    VR_CHECK(mixer.play(0, "idle", 1.0));
    // Walk 6 -> 15 passes 12 at the step's end weight 1 - smoothstep(0.375) = 0.684.
    mixer.advance(0.375);
    const auto first = drained(instance.events());
    VR_CHECK(first.size() == (threshold <= 0.684 ? 1u : 0u));
    // Walk 15 -> 27 passes 24 (frame 0) at weight 1 - smoothstep(0.875) = 0.043.
    mixer.advance(0.5);
    const auto second = drained(instance.events());
    VR_CHECK(second.size() == (threshold <= 0.043 ? 1u : 0u));
  }
  Instance instance(character);
  instance.mixer().set_event_threshold(2.0);
  VR_CHECK(instance.mixer().event_threshold() == 1.0);
}

// A queued action fires its keys from its start, including the time carried over.
void queued_action(const Character& character) {
  Instance instance(character);
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "idle", 0.0));
  VR_CHECK(mixer.queue(0, "walk", 0.0));
  mixer.advance(1.25);  // idle ends at 1 s; walk starts with 0.25 s (6 frames) carried over
  const auto events = instance.events().events();
  VR_CHECK(events.size() == 1);
  VR_CHECK(events.size() == 1 && events[0].action == character.find_action("walk") && events[0].frame == 0.0);
  instance.events().clear();
}

// Driven mode fires nothing; a weight-0 track fires nothing; the buffer overflows without growing.
void driven_weight_and_overflow(const Character& character) {
  Instance instance(character);
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "walk", 0.0));
  const DrivenLayer layer{character.find_action("walk"), 0.5, 1.0, false};
  mixer.set_driven(std::span<const DrivenLayer>(&layer, 1));
  mixer.advance(1.0);
  VR_CHECK(instance.events().events().empty());
  mixer.clear_driven();
  mixer.set_track_weight(0, 0.0);
  mixer.advance(1.0);
  VR_CHECK(instance.events().events().empty());
  mixer.set_track_weight(0, 1.0);
  mixer.advance(1000.0);  // 2000 keys pass
  VR_CHECK(instance.events().events().size() == EventBuffer::kEventCapacity);
  VR_CHECK(instance.events().overflowed());
  instance.events().clear();
  VR_CHECK(!instance.events().overflowed() && instance.events().events().empty());
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_events_tests <samples directory>\n");
    return 2;
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(std::string(argv[1]) + "/cutout_minimal.vchar.json", bytes, character, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  loop_boundary(character);
  mixer_track(character);
  crossfade_threshold(character);
  queued_action(character);
  driven_weight_and_overflow(character);
  return vecto_runtime::test::finish("events");
}
