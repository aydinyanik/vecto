// GAME-034: clips, bounds and attach points (chunks CLIP and PNTS). Round trip of the JSON and
// binary forms and the feature bits, validation rules, point-in-bounds hit tests and
// attach-point world transforms after posing (sample clip_points: the Arm Bone turns 0 to 90
// degrees over frames 0 to 10), and no allocation by any query. Global operator new is replaced
// by a counting allocator for this executable only.

#include "check.hpp"
#include "vecto_runtime/clip_bounds.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdlib>
#include <limits>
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

LoadError load_error(const CharacterData& data) {
  const std::vector<std::uint8_t> bytes = tools::encode_binary(data);
  Character character;
  return Character::load(bytes, character).error;
}

void check_round_trip(const CharacterData& data) {
  const std::vector<std::uint8_t> bytes = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  VR_CHECK((character.required_features() & feature::clips_and_bounds) != 0);  // it has a clip
  VR_CHECK((character.optional_features() & feature::attach_points) != 0);
  VR_CHECK(character.shape_count() == 3);
  VR_CHECK(character.shape_contour_count() == 3);
  VR_CHECK(character.shape_point_count() == 12);
  VR_CHECK(character.clip_slot_count() == 1);
  VR_CHECK(character.attach_point_count() == 1);
  // The binary form decodes to the same JSON text.
  VR_CHECK(tools::write_json(tools::decode_character(character)) == tools::write_json(data));
}

void check_features(const CharacterData& sample) {
  // Bounds alone, and attach points, are optional features: an older runtime may skip them.
  CharacterData bounds_only = sample;
  bounds_only.shapes.erase(bounds_only.shapes.begin());
  bounds_only.shape_contours.erase(bounds_only.shape_contours.begin());
  bounds_only.shape_points.erase(bounds_only.shape_points.begin(), bounds_only.shape_points.begin() + 4);
  bounds_only.clip_slots.clear();
  for (ShapeRecord& shape : bounds_only.shapes) {
    shape.first_contour -= 1;
    shape.first_slot = 0;
  }
  for (ShapeContourRecord& contour : bounds_only.shape_contours) {
    contour.first_point -= 4;
  }
  VR_CHECK((tools::required_features_of(bounds_only) & feature::clips_and_bounds) == 0);
  VR_CHECK((tools::optional_features_of(bounds_only) & feature::clips_and_bounds) != 0);
  VR_CHECK(load_error(bounds_only) == LoadError::none);
  // Without shapes or points the file keeps its bytes: no CLIP or PNTS chunk, no feature bit.
  CharacterData plain = sample;
  plain.shapes.clear();
  plain.shape_contours.clear();
  plain.shape_points.clear();
  plain.clip_slots.clear();
  plain.attach_points.clear();
  VR_CHECK(((tools::required_features_of(plain) | tools::optional_features_of(plain)) &
            (feature::clips_and_bounds | feature::attach_points)) == 0);
  CharacterData without_clip_json;
  std::string error;
  VR_CHECK(tools::read_json(tools::write_json(plain), without_clip_json, error));
  VR_CHECK(tools::write_json(plain).find("\"bounds\"") == std::string::npos);
}

void check_invalid(const CharacterData& sample) {
  {
    CharacterData data = sample;  // a contour with two points
    data.shape_contours[0].point_count = 2;
    data.shape_contours[1].first_point = 2;
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
  {
    CharacterData data = sample;  // a clip that lists no slot
    data.shapes[0].slot_count = 0;
    data.clip_slots.clear();
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
  {
    CharacterData data = sample;  // a clip after a bounds shape
    std::swap(data.shapes[0], data.shapes[1]);
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
  {
    CharacterData data = sample;  // a node out of range
    data.attach_points[0].node = static_cast<std::uint32_t>(data.nodes.size());
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
  {
    CharacterData data = sample;  // two bounds with one name
    data.shapes[2].name = data.shapes[1].name;
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
  {
    CharacterData data = sample;  // a point that is not finite
    data.shape_points[5].x = std::numeric_limits<float>::infinity();
    VR_CHECK(load_error(data) == LoadError::invalid_data);
  }
}

void check_queries(const Character& character) {
  const std::uint32_t hitbox = find_bounds(character, "Hitbox");
  const std::uint32_t hand_box = find_bounds(character, "Hand Box");
  const std::uint32_t visor = find_clip(character, "Visor Mask");
  const std::uint32_t hand_tip = find_attach_point(character, "Hand Tip");
  VR_CHECK(hitbox != kNone && hand_box != kNone && visor != kNone && hand_tip != kNone);
  VR_CHECK(find_bounds(character, "Visor Mask") == kNone);  // a clip is not a bounds shape
  VR_CHECK(clip_of_slot(character, character.find_slot("Glass")) == visor);
  VR_CHECK(clip_of_slot(character, character.find_slot("Body")) == kNone);

  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("swing"));
  instance.set_frame(0.0);
  instance.pose(pose);
  double frame[6];
  attach_point_frame(instance, hand_tip, frame);
  VR_CHECK_NEAR(frame[4], 40.0, 1e-4);  // the Arm's pivot (0, 30) plus 40 along it
  VR_CHECK_NEAR(frame[5], 30.0, 1e-4);
  VR_CHECK_NEAR(frame[0], 1.0, 1e-6);
  VR_CHECK(shape_contains(instance, hand_box, 40.0, 30.0));
  VR_CHECK(!shape_contains(instance, hand_box, 0.0, 70.0));
  VR_CHECK(hit_test_bounds(instance, 0.0, 0.0) == hitbox);
  VR_CHECK(hit_test_bounds(instance, 40.0, 30.0) == hand_box);
  VR_CHECK(hit_test_bounds(instance, 100.0, 100.0) == kNone);
  // The clip's diamond on the Visor node (at x 40): its corner (56, 0) is on the edge, (55, 0) inside.
  VR_CHECK(shape_contains(instance, visor, 55.0, 0.0));
  VR_CHECK(!shape_contains(instance, visor, 55.0, 12.0));

  // Frame 10: the Arm turned 90 degrees clockwise; Hand Tip and Hand Box follow it.
  instance.set_frame(10.0);
  instance.pose(pose);
  attach_point_frame(instance, hand_tip, frame);
  VR_CHECK_NEAR(frame[4], 0.0, 1e-4);
  VR_CHECK_NEAR(frame[5], 70.0, 1e-4);
  VR_CHECK_NEAR(frame[0], 0.0, 1e-6);  // x axis now points down
  VR_CHECK_NEAR(frame[1], 1.0, 1e-6);
  VR_CHECK(shape_contains(instance, hand_box, 0.0, 70.0));
  VR_CHECK(!shape_contains(instance, hand_box, 40.0, 30.0));
  VR_CHECK(hit_test_bounds(instance, 0.0, 70.0) == hand_box);
  double inverse[6];
  VR_CHECK(shape_inverse_frame(instance, hand_box, inverse));
  VR_CHECK_NEAR(inverse[0] * 0.0 + inverse[2] * 70.0 + inverse[4], 40.0, 1e-4);  // back into the Arm's frame

  // No query allocates.
  instance.set_frame(5.0);
  instance.pose(pose);
  const std::size_t before = allocations;
  bool inside = false;
  for (int step = 0; step < 100; ++step) {
    inside = shape_contains(instance, hand_box, step * 0.5, 50.0) || inside;
    attach_point_frame(instance, hand_tip, frame);
    (void)hit_test_bounds(instance, step * 0.5, 0.0);
    (void)find_bounds(character, "Hand Box");
    (void)clip_of_slot(character, 1);
  }
  VR_CHECK(allocations == before);
  VR_CHECK(inside);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_clip_tests <samples directory>\n");
    return 2;
  }
  const std::string text = test::read_text(std::string(argv[1]) + "/clip_points.vchar.json");
  CharacterData sample;
  std::string error;
  VR_CHECK(tools::read_json(text, sample, error));
  if (!error.empty()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  check_round_trip(sample);
  check_features(sample);
  check_invalid(sample);
  const std::vector<std::uint8_t> bytes = tools::encode_binary(sample);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  check_queries(character);
  return test::finish("vecto_runtime_clip_tests");
}
