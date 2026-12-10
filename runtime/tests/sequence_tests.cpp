// GAME-033: sequence attachments. Round trip of the JSON and binary forms, validation of
// the SEQN rules and sequence_frame keys, the frame and quad a slot shows per action
// frame (held, repeated and blank exposures), the step rule during a mixer crossfade, and
// no allocation when posing after warm-up. Global operator new is replaced by a counting
// allocator for this executable only.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace {

std::size_t allocations = 0;

void* counted_allocation(std::size_t size) {
  ++allocations;
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    std::abort();
  }
  return memory;
}

}  // namespace

void* operator new(std::size_t size) {
  return counted_allocation(size);
}

void* operator new[](std::size_t size) {
  return counted_allocation(size);
}

void operator delete(void* memory) noexcept {
  std::free(memory);
}

void operator delete[](void* memory) noexcept {
  std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
  std::free(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
  std::free(memory);
}

namespace {

using namespace vecto_runtime;
using tools::CharacterData;

LoadError load_error(const std::vector<std::uint8_t>& bytes) {
  Character character;
  return Character::load(bytes, character).error;
}

void round_trip(const std::string& sample_text, std::vector<std::uint8_t>& binary) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));
  if (!error.empty()) {
    std::fprintf(stderr, "read_json: %s\n", error.c_str());
  }
  binary = tools::encode_binary(data);
  Character character;
  const LoadStatus status = Character::load(binary, character);
  VR_CHECK(status.ok());
  if (!status.ok()) {
    std::fprintf(stderr, "load: %s\n", status.message.c_str());
    binary.clear();
    return;
  }
  const std::string text = tools::write_json(tools::decode_character(character));
  VR_CHECK(text == sample_text);
  CharacterData again;
  VR_CHECK(tools::read_json(text, again, error));
  VR_CHECK(tools::encode_binary(again) == binary);

  VR_CHECK(character.required_features() == (feature::slot_tracks | feature::sequences));
  VR_CHECK(character.sequence_count() == 1);
  VR_CHECK(character.sequence_frame_count() == 3);
  VR_CHECK(character.sequence(0).setup_frame == 0);
  VR_CHECK(character.sequence_frame(2).region == character.sequence_frame(0).region);
}

// Frame of the "talk" action at each whole frame: 0 held, 1 held three frames, the
// repeated cel 2 (same region as 0), a blank, then 1 again.
void frames_per_action_frame(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;

  // Setup pose: the setup frame, the "closed" region (8 x 4, pivot at its centre) on the
  // root at (10, 20).
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 0);
  VR_CHECK(pose.draws().size() == 1);
  VR_CHECK_NEAR(pose.vertices()[0].x, 6, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[0].y, 18, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[2].x, 14, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[2].y, 22, 1e-6);

  VR_CHECK(instance.set_action("talk"));
  const std::uint32_t expected[8] = {0, 0, 1, 1, 1, 2, kNone, 1};
  for (std::uint32_t frame = 0; frame < 8; ++frame) {
    instance.set_frame(frame + 0.5);
    instance.pose(pose);
    VR_CHECK(instance.sequence_frame(0) == expected[frame]);
    VR_CHECK(pose.draws().size() == (expected[frame] == kNone ? 0u : 1u));
  }

  // The "open" region (8 x 8) at frame (0, 2) and page texel x 8 of 32.
  instance.set_frame(3);
  instance.pose(pose);
  VR_CHECK_NEAR(pose.vertices()[0].x, 6, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[0].y, 18, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[2].y, 26, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[0].u, 0.25, 1e-6);

  // A looping action wraps: frame 8 is frame 0 again.
  instance.set_frame(8);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 0);
}

// A sequence frame is a step channel: during a crossfade the incoming action's frame shows
// from half the crossfade weight on (runtime/spec/format.md section 12.2).
void crossfade(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "open", 0.0));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 1);

  // Crossfade to "talk" (frame 0 shows cel 0) over 0.1 s: smoothstep(0.4) = 0.352.
  VR_CHECK(mixer.play(0, "talk", 0.1));
  mixer.advance(0.04);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 1);
  // smoothstep(0.6) = 0.648: the incoming side wins.
  mixer.advance(0.02);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 0);

  // A track of weight below one half keeps the layer under it (the setup frame).
  mixer.clear();
  VR_CHECK(mixer.play(0, "open", 0.0));
  mixer.set_track_weight(0, 0.4);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 0);
  mixer.set_track_weight(0, 0.5);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 1);

  // An additive layer ignores step channels.
  mixer.clear();
  mixer.set_track_additive(0, true);
  VR_CHECK(mixer.play(0, "open", 0.0));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(0) == 0);
}

void invalid_sequences(const std::string& sample_text) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));

  CharacterData beyond = data;
  beyond.keys[2].value = 3.0f;  // the sequence has 3 frames
  VR_CHECK(load_error(tools::encode_binary(beyond)) == LoadError::invalid_data);

  CharacterData fraction = data;
  fraction.keys[1].value = 0.5f;
  VR_CHECK(load_error(tools::encode_binary(fraction)) == LoadError::invalid_data);

  CharacterData eased = data;
  eased.keys[0].interpolation = static_cast<std::uint32_t>(Interpolation::linear);  // step only
  VR_CHECK(load_error(tools::encode_binary(eased)) == LoadError::invalid_data);

  CharacterData setup = data;
  setup.sequences[0].setup_frame = 3;
  VR_CHECK(load_error(tools::encode_binary(setup)) == LoadError::invalid_data);

  CharacterData region = data;
  region.sequence_frames[1].region = 7;
  VR_CHECK(load_error(tools::encode_binary(region)) == LoadError::invalid_data);

  CharacterData orphan = data;
  orphan.sequence_frames.push_back(orphan.sequence_frames[0]);  // a frame no sequence uses
  VR_CHECK(load_error(tools::encode_binary(orphan)) == LoadError::invalid_data);

  CharacterData empty = data;
  empty.sequences[0].frame_count = 0;
  empty.sequence_frames.clear();
  VR_CHECK(load_error(tools::encode_binary(empty)) == LoadError::invalid_data);

  // A file using sequences without listing the feature bit is rejected.
  std::vector<std::uint8_t> unlisted = tools::encode_binary(data);
  std::uint64_t required = 0;
  std::memcpy(&required, unlisted.data() + 8, sizeof(required));
  required &= ~feature::sequences;
  std::memcpy(unlisted.data() + 8, &required, sizeof(required));
  VR_CHECK(load_error(unlisted) == LoadError::invalid_data);

  // A frame without a region draws nothing.
  CharacterData blank = data;
  blank.sequence_frames[0].region = kNone;
  const std::vector<std::uint8_t> bytes = tools::encode_binary(blank);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK(pose.draws().empty());
  VR_CHECK(instance.sequence_frame(0) == kNone);
}

void no_allocation(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("talk"));
  VR_CHECK(instance.mixer().play(1, "open", 0.0));  // the mixer is warmed up too
  instance.mixer().clear();
  instance.set_frame(0);
  instance.pose(pose);  // warm-up: the pose buffers reach their size
  const std::size_t before = allocations;
  std::uint32_t shown = 0;
  for (int step = 0; step < 1000; ++step) {
    instance.set_frame(static_cast<double>(step % 9));
    instance.pose(pose);
    shown += instance.sequence_frame(0) == kNone ? 0u : 1u;
  }
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }
  VR_CHECK(shown > 0);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_sequence_tests <samples directory>\n");
    return 2;
  }
  const std::string sample = vecto_runtime::test::read_text(std::string(argv[1]) + "/sequence_minimal.vchar.json");
  VR_CHECK(!sample.empty());
  std::vector<std::uint8_t> binary;
  round_trip(sample, binary);
  if (!binary.empty()) {
    frames_per_action_frame(binary);
    crossfade(binary);
    no_allocation(binary);
  }
  invalid_sequences(sample);
  return vecto_runtime::test::finish("sequence");
}
