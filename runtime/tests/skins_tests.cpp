// GAME-032: skins. Round trip of the JSON and binary forms, validation of the SKNS rules and
// Active Skin keys, the frame each slot shows with the setup skin, a chosen skin, no skin and a
// combined skin, an attachment and a tint game code sets, the Active Skin track of an action
// (over game code's skin, step only, across a crossfade), and no allocation when posing after
// warm-up. Global operator new is replaced by a counting allocator for this executable only.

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

// Slots of the sample: 0 "hat" (Cap, Helmet, Crown; setup Cap), 1 "weapon" (Sword, Axe; setup
// nothing). Skins: "knight" (setup; Helmet, Sword) and "farmer" (Cap, Axe).
constexpr std::uint32_t kHat = 0;
constexpr std::uint32_t kWeapon = 1;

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

  VR_CHECK((character.required_features() & feature::skins) != 0);
  VR_CHECK(character.skin_set_count() == 2);
  VR_CHECK(character.skin_entry_count() == 4);
  VR_CHECK(character.frame_name_count() == character.sequence_frame_count());
  VR_CHECK(character.skin_set(0).setup == 1);
}

void shown_skins(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;

  // The setup skin: Helmet and Sword.
  instance.pose(pose);
  VR_CHECK(instance.skins().size() == 1);
  VR_CHECK(instance.sequence_frame(kHat) == 1);
  VR_CHECK(instance.sequence_frame(kWeapon) == 0);
  VR_CHECK(pose.draws().size() == 2);

  VR_CHECK(instance.set_skin("farmer"));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 0);
  VR_CHECK(instance.sequence_frame(kWeapon) == 1);

  // No skin: each slot's own setup frame (the weapon shows nothing).
  VR_CHECK(instance.set_skin(""));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 0);
  VR_CHECK(instance.sequence_frame(kWeapon) == kNone);
  VR_CHECK(pose.draws().size() == 1);

  // A combined skin: the later one wins the slots both list.
  VR_CHECK(instance.set_skin("farmer"));
  VR_CHECK(instance.add_skin("knight"));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 1);
  VR_CHECK(instance.skins().size() == 2);
  VR_CHECK(!instance.set_skin("wizard"));
  VR_CHECK(instance.skins().size() == 2);  // an unknown name changes nothing

  // An attachment game code sets wins over the skins until cleared.
  VR_CHECK(instance.set_attachment(kHat, "Crown"));
  VR_CHECK(!instance.set_attachment(kHat, "Axe"));  // a drawing of another slot
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 2);
  VR_CHECK(instance.set_attachment(kWeapon, ""));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kWeapon) == kNone);
  VR_CHECK(instance.clear_attachment(kHat) && instance.clear_attachment(kWeapon));
  instance.reset_skins();
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 1);
  VR_CHECK(instance.sequence_frame(kWeapon) == 0);

  // A slot tint multiplies the vertex color, opacity included.
  VR_CHECK(instance.set_slot_tint(kHat, 1.0, 0.0, 0.5, 0.5));
  instance.pose(pose);
  VR_CHECK_NEAR(pose.vertices()[0].g, 0, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[0].b, 0.5, 1e-6);
  VR_CHECK_NEAR(pose.vertices()[0].a, 0.5, 1e-6);
  VR_CHECK(instance.clear_slot_tint(kHat));
  instance.pose(pose);
  VR_CHECK_NEAR(pose.vertices()[0].a, 1, 1e-6);

  // The Active Skin track of "change" decides over game code's skin: farmer from frame 0, no
  // skin from frame 4.
  VR_CHECK(instance.set_action("change"));
  instance.set_frame(1);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 0);
  VR_CHECK(instance.sequence_frame(kWeapon) == 1);
  instance.set_frame(5);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kWeapon) == kNone);

  // A sequence_frame track (exposures) is under the skin: "talk" keys the Crown, knight shows
  // the Helmet.
  VR_CHECK(instance.set_action("talk"));
  instance.set_frame(1);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 1);
  VR_CHECK(instance.set_skin(""));
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kHat) == 2);

  // Active Skin is a step channel: crossfading from "talk" to "change", farmer shows from
  // half the weight on.
  VR_CHECK(instance.mixer().play(0, "talk", 0.0));
  instance.mixer().advance(0.0);
  VR_CHECK(instance.mixer().play(0, "change", 1.0));
  instance.mixer().advance(0.25);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kWeapon) == kNone);
  instance.mixer().advance(0.5);
  instance.pose(pose);
  VR_CHECK(instance.sequence_frame(kWeapon) == 1);
}

void invalid_skins(const std::string& sample_text) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));

  CharacterData frame = data;
  frame.skin_entries[1].frame = 2;  // the weapon has 2 frames
  VR_CHECK(load_error(tools::encode_binary(frame)) == LoadError::invalid_data);

  CharacterData twice = data;
  twice.skin_entries[1].slot = kHat;  // knight names the hat twice
  VR_CHECK(load_error(tools::encode_binary(twice)) == LoadError::invalid_data);

  CharacterData setups = data;
  setups.skin_sets[1].setup = 1;
  VR_CHECK(load_error(tools::encode_binary(setups)) == LoadError::invalid_data);

  CharacterData named = data;
  named.skin_sets[1].name = named.skin_sets[0].name;
  VR_CHECK(load_error(tools::encode_binary(named)) == LoadError::invalid_data);

  CharacterData key = data;
  key.keys[0].value = 2.0f;  // two skins
  VR_CHECK(load_error(tools::encode_binary(key)) == LoadError::invalid_data);

  CharacterData eased = data;
  eased.keys[0].interpolation = static_cast<std::uint32_t>(Interpolation::linear);  // step only
  VR_CHECK(load_error(tools::encode_binary(eased)) == LoadError::invalid_data);

  CharacterData names = data;
  names.frame_names.pop_back();  // every frame or none
  VR_CHECK(load_error(tools::encode_binary(names)) == LoadError::invalid_data);

  // A file using skins without listing the feature bit is rejected.
  std::vector<std::uint8_t> unlisted = tools::encode_binary(data);
  std::uint64_t required = 0;
  std::memcpy(&required, unlisted.data() + 8, sizeof(required));
  required &= ~feature::skins;
  std::memcpy(unlisted.data() + 8, &required, sizeof(required));
  VR_CHECK(load_error(unlisted) == LoadError::invalid_data);

  // Without frame names the skins still work; set_attachment by name cannot.
  CharacterData unnamed = data;
  unnamed.frame_names.clear();
  const std::vector<std::uint8_t> bytes = tools::encode_binary(unnamed);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  VR_CHECK(!instance.set_attachment(kHat, "Crown"));
}

void no_allocation(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("change"));
  VR_CHECK(instance.mixer().play(1, "talk", 0.0));  // the mixer is warmed up too
  instance.mixer().clear();
  VR_CHECK(instance.set_skin("farmer"));
  VR_CHECK(instance.add_skin("knight"));
  VR_CHECK(instance.set_attachment(kHat, "Crown"));
  VR_CHECK(instance.set_slot_tint(kWeapon, 1.0, 0.5, 0.5, 1.0));
  instance.set_frame(0);
  instance.pose(pose);  // warm-up: the pose buffers reach their size
  const std::size_t before = allocations;
  std::uint32_t shown = 0;
  for (int step = 0; step < 1000; ++step) {
    instance.set_frame(static_cast<double>(step % 9));
    if (step % 3 == 0) {
      (void)instance.set_skin(step % 2 == 0 ? "knight" : "farmer");
      (void)instance.add_skin("knight");
    }
    instance.pose(pose);
    shown += instance.sequence_frame(kWeapon) == kNone ? 0u : 1u;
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
    std::fprintf(stderr, "usage: vecto_runtime_skins_tests <samples directory>\n");
    return 2;
  }
  const std::string sample_text = vecto_runtime::test::read_text(std::string(argv[1]) + "/skins_minimal.vchar.json");
  std::vector<std::uint8_t> binary;
  round_trip(sample_text, binary);
  if (!binary.empty()) {
    shown_skins(binary);
    invalid_skins(sample_text);
    no_allocation(binary);
  }
  return vecto_runtime::test::finish("vecto_runtime_skins_tests");
}
