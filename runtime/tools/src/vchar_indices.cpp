// GAME-012: `vchar pose <file> <action> <frame> --indices`: every mesh draw's triangle order
// at that frame, which a keyed In Front changes (runtime/spec/format.md, "In Front order").

#include "vchar_indices.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <string>
#include <system_error>
#include <vector>

namespace vecto_runtime::tools {

int pose_indices(const std::string& path, std::string_view action_name, std::string_view frame_text) {
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!load_any(path, bytes, character, error)) {
    std::fprintf(stderr, "vchar: %s\n", error.c_str());
    return 1;
  }
  double frame = 0;
  const auto parsed = parse_decimal(frame_text.data(), frame_text.data() + frame_text.size(), frame);
  if (parsed.ec != std::errc() || parsed.ptr != frame_text.data() + frame_text.size()) {
    std::fprintf(stderr, "vchar: frame must be a number: %s\n", std::string(frame_text).c_str());
    return 1;
  }
  Instance instance(character);
  if (!instance.set_action(action_name)) {
    std::fprintf(stderr, "vchar: no action named '%s'\n", std::string(action_name).c_str());
    return 1;
  }
  instance.set_frame(frame);
  Pose result;
  instance.pose(result);
  std::printf("# triangle order at frame %s of '%s': indices <slot> i0 i1 ..., relative to the draw's first vertex\n",
              std::string(frame_text).c_str(), std::string(action_name).c_str());
  for (const DrawItem& draw : result.draws()) {
    if (character.attachment(draw.attachment).kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      continue;
    }
    std::uint32_t first = result.indices()[draw.first_index];
    for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
      first = std::min(first, result.indices()[index]);
    }
    const std::string_view slot = character.string(character.slot(draw.slot).name);
    std::string line = "indices " + std::string(slot);
    for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
      line += " " + std::to_string(result.indices()[index] - first);
    }
    std::printf("%s\n", line.c_str());
  }
  return 0;
}

}  // namespace vecto_runtime::tools
