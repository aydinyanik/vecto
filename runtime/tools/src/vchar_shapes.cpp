// GAME-034: `vchar shapes` prints attach points, clips and bounds of a pose (vchar_shapes.hpp).

#include "vchar_shapes.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vecto_runtime/clip_bounds.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <charconv>
#include <cstdio>
#include <system_error>

namespace vecto_runtime::tools {

namespace {

std::string number(double value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<float>(value));
  return std::string(buffer, result.ptr);
}

bool parse(std::string_view text, double& out) {
  const auto result = parse_decimal(text.data(), text.data() + text.size(), out);
  return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

int report(const std::string& error) {
  std::fprintf(stderr, "vchar: %s\n", error.c_str());
  return 1;
}

void print_name(const char* kind, std::string_view name) {
  std::printf("%s %.*s", kind, static_cast<int>(name.size()), name.data());
}

}  // namespace

int pose_shapes(const std::string& path, std::string_view action_name, std::string_view frame_text,
                const std::vector<std::string>& point) {
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!load_any(path, bytes, character, error)) {
    return report(error);
  }
  double frame = 0.0;
  double x = 0.0;
  double y = 0.0;
  if (!parse(frame_text, frame)) {
    return report("frame must be a number: " + std::string(frame_text));
  }
  if (point.size() == 2 && (!parse(point[0], x) || !parse(point[1], y))) {
    return report("the point must be two numbers");
  }
  Instance instance(character);
  if (action_name == "-") {
    instance.set_action_index(kNone);
  } else if (!instance.set_action(action_name)) {
    return report("no action named '" + std::string(action_name) + "'");
  }
  instance.set_frame(frame);
  Pose pose;
  instance.pose(pose);

  for (std::uint32_t index = 0; index < character.attach_point_count(); ++index) {
    double f[6];
    attach_point_frame(instance, index, f);
    print_name("point", character.string(character.attach_point(index).name));
    for (const double value : f) {
      std::printf(" %s", number(value).c_str());
    }
    std::printf("\n");
  }
  for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
    const ShapeRecord shape = character.shape(index);
    const bool clip = shape.kind == static_cast<std::uint32_t>(ShapeKind::clip);
    print_name(clip ? "clip" : "bounds", character.string(shape.name));
    for (std::uint32_t entry = 0; entry < shape.slot_count; ++entry) {
      std::printf(" %u", static_cast<unsigned>(character.clip_slot(shape.first_slot + entry)));
    }
    std::printf("\n");
  }
  if (point.size() == 2) {
    for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
      print_name("inside", character.string(character.shape(index).name));
      std::printf(" %d\n", shape_contains(instance, index, x, y) ? 1 : 0);
    }
    const std::uint32_t hit = hit_test_bounds(instance, x, y);
    if (hit == kNone) {
      std::printf("hit -\n");
    } else {
      print_name("hit", character.string(character.shape(hit).name));
      std::printf("\n");
    }
  }
  return 0;
}

}  // namespace vecto_runtime::tools
