// GAME-035: Draw Order. The shared rule (part_draw_order), the JSON and binary round trip of
// a file with DORD, validation, the slot order per action frame (a slot and a node entry),
// the step rule under the mixer, the sleep key, and no allocation when posing after warm-up.
// Global operator new is replaced by a counting allocator for this executable only.

#include "check.hpp"
#include "vecto/core/part_draw_order.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <array>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>
#include <string>
#include <utility>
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
using vecto::core::PartDrawOrderMove;

LoadError load_error(const std::vector<std::uint8_t>& bytes) {
  Character character;
  return Character::load(bytes, character).error;
}

std::vector<std::uint32_t> ordered(std::initializer_list<PartDrawOrderMove> moves) {
  std::vector<std::uint32_t> order{0, 1, 2, 3, 4};
  std::vector<std::uint32_t> scratch(order.size());
  const std::vector<PartDrawOrderMove> list(moves);
  vecto::core::part_draw_order(list, order, scratch);
  return order;
}

// The rule of runtime/spec/format.md section 24.2 on five parts.
void rule() {
  VR_CHECK((ordered({{1, 2, 1}}) == std::vector<std::uint32_t>{0, 3, 1, 2, 4}));
  VR_CHECK((ordered({{3, 1, -3}}) == std::vector<std::uint32_t>{3, 0, 1, 2, 4}));
  VR_CHECK((ordered({{0, 1, 99}}) == std::vector<std::uint32_t>{1, 2, 3, 4, 0}));  // clamped to the front
  VR_CHECK((ordered({{4, 1, -99}}) == std::vector<std::uint32_t>{4, 0, 1, 2, 3}));  // clamped to the back
  VR_CHECK((ordered({{1, 2, 0}}) == std::vector<std::uint32_t>{0, 1, 2, 3, 4}));
  // An outer block first, then a part inside it, counted among all parts.
  VR_CHECK((ordered({{1, 2, -1}, {2, 1, 5}}) == std::vector<std::uint32_t>{1, 0, 3, 4, 2}));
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

  VR_CHECK(character.required_features() ==
           (feature::region_attachments | feature::slot_tracks | feature::draw_order));
  VR_CHECK(character.draw_order_count() == 2);
  const DrawOrderRecord arm = character.draw_order(0);
  VR_CHECK(arm.target_kind == static_cast<std::uint32_t>(TargetKind::node) && arm.target == 1);
  VR_CHECK(arm.first_slot == 1 && arm.slot_count == 2 && arm.offset == 0);
  const DrawOrderRecord sword = character.draw_order(1);
  VR_CHECK(sword.target_kind == static_cast<std::uint32_t>(TargetKind::slot) && sword.target == 1);
  VR_CHECK(sword.first_slot == 1 && sword.slot_count == 1);
}

std::vector<std::uint32_t> drawn(const Pose& pose) {
  std::vector<std::uint32_t> slots;
  for (const DrawItem& draw : pose.draws()) {
    slots.push_back(draw.slot);
  }
  return slots;
}

using Order = std::vector<std::uint32_t>;

// Slots: body (0), sword (1) and hand (2), the last two on the arm. "swing" keys the sword
// one part back from frame 10 to 18; "behind" keys the arm, with its sword and hand, one part
// back.
void single_action(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{0, 1, 2}));
  VR_CHECK(instance.set_action("swing"));
  const std::array<std::pair<double, Order>, 4> expected{{{5, {0, 1, 2}}, {12, {1, 0, 2}}, {17.5, {1, 0, 2}},
                                                          {19, {0, 1, 2}}}};
  for (const auto& [frame, order] : expected) {
    instance.set_frame(frame);
    instance.pose(pose);
    VR_CHECK(drawn(pose) == order);
    VR_CHECK((Order(instance.slot_order().begin(), instance.slot_order().end()) == order));
  }
  VR_CHECK(instance.set_action("behind"));
  instance.set_frame(1);
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{1, 2, 0}));

  // GAME-061: a pose with the same values sleeps; a change of order alone writes output.
  VR_CHECK(instance.set_action("swing"));
  instance.set_frame(5);
  instance.pose(pose);
  instance.set_frame(6);
  instance.pose(pose);
  VR_CHECK(!instance.last_pose_changed());
  instance.set_frame(11);
  instance.pose(pose);
  VR_CHECK(instance.last_pose_changed());
  VR_CHECK((drawn(pose) == Order{1, 0, 2}));
}

// draw_order is a step channel under the mixer (runtime/spec/format.md sections 12.2 and 20.2).
void mixer(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "behind", 0.0));
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{1, 2, 0}));

  // Crossfade to "swing" (no arm track: the arm's rest 0) over 0.1 s: smoothstep(0.4) = 0.352.
  VR_CHECK(mixer.play(0, "swing", 0.1));
  mixer.advance(0.04);
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{1, 2, 0}));
  mixer.advance(0.02);  // smoothstep(0.6) = 0.648: the incoming side wins
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{0, 1, 2}));

  // A track below half weight keeps the rest order.
  mixer.clear();
  VR_CHECK(mixer.play(0, "behind", 0.0));
  mixer.set_track_weight(0, 0.4);
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{0, 1, 2}));
  mixer.set_track_weight(0, 0.5);
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{1, 2, 0}));

  // An additive layer ignores it.
  mixer.clear();
  mixer.set_track_additive(0, true);
  VR_CHECK(mixer.play(0, "behind", 0.0));
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{0, 1, 2}));
}

void invalid(const std::string& sample_text) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));
  const auto rejected = [](const CharacterData& changed) {
    return load_error(tools::encode_binary(changed)) == LoadError::invalid_data;
  };
  // keys: swing 0, -1, 0; behind -1.
  CharacterData fraction = data;
  fraction.keys[1].value = -0.5f;
  VR_CHECK(rejected(fraction));
  CharacterData beyond = data;
  beyond.keys[3].value = -100.0f;
  VR_CHECK(rejected(beyond));
  CharacterData eased = data;
  eased.keys[0].interpolation = static_cast<std::uint32_t>(Interpolation::linear);
  VR_CHECK(rejected(eased));
  CharacterData wide = data;
  wide.draw_orders[1].slot_count = 2;  // a slot's block is the slot itself
  VR_CHECK(rejected(wide));
  CharacterData partial = data;
  partial.draw_orders[0].slot_count = 1;  // the arm's block holds both of its slots
  VR_CHECK(rejected(partial));
  CharacterData swapped = data;
  std::swap(swapped.draw_orders[0], swapped.draw_orders[1]);  // outer entries first
  VR_CHECK(rejected(swapped));
  CharacterData orphan = data;
  orphan.draw_orders.pop_back();  // the sword's track has no entry
  VR_CHECK(rejected(orphan));
  CharacterData offset = data;
  offset.draw_orders[0].offset = 100;
  VR_CHECK(rejected(offset));

  // A file using Draw Order without listing the feature bit is rejected.
  std::vector<std::uint8_t> unlisted = tools::encode_binary(data);
  std::uint64_t required = 0;
  std::memcpy(&required, unlisted.data() + 8, sizeof(required));
  required &= ~feature::draw_order;
  std::memcpy(unlisted.data() + 8, &required, sizeof(required));
  VR_CHECK(load_error(unlisted) == LoadError::invalid_data);

  // A rest value without any track moves the slot in every pose.
  CharacterData rest = data;
  rest.actions.clear();
  rest.tracks.clear();
  rest.keys.clear();
  rest.draw_orders[1].offset = 1;
  const std::vector<std::uint8_t> bytes = tools::encode_binary(rest);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK((drawn(pose) == Order{0, 2, 1}));
}

void no_allocation(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("swing"));
  VR_CHECK(instance.mixer().play(1, "behind", 0.0));  // the mixer is warmed up too
  instance.mixer().clear();
  instance.set_frame(0);
  instance.pose(pose);  // warm-up: the pose buffers reach their size
  const std::size_t before = allocations;
  for (int step = 0; step < 1000; ++step) {
    instance.set_frame(static_cast<double>(step % 20));
    instance.pose(pose);
  }
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_draw_order_tests <samples directory>\n");
    return 2;
  }
  const std::string sample =
      vecto_runtime::test::read_text(std::string(argv[1]) + "/draw_order_minimal.vchar.json");
  VR_CHECK(!sample.empty());
  rule();
  std::vector<std::uint8_t> binary;
  round_trip(sample, binary);
  if (!binary.empty()) {
    single_action(binary);
    mixer(binary);
    invalid(sample);
    no_allocation(binary);
  }
  return vecto_runtime::test::finish("draw_order");
}
