// vchar: validate, convert and pose Vecto Character files.

#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vchar_indices.hpp"  // GAME-012
#include "vchar_shapes.hpp"   // GAME-034

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

using namespace vecto_runtime;

constexpr const char* kUsage =
    "usage:\n"
    "  vchar validate <file>\n"
    "  vchar convert <input> <output>       output ending in .json is written as JSON, else binary\n"
    "  vchar pose <file> <action> <frame> [--vertices]\n"
"  vchar pose <file> <action> <frame> --target <node> <x> <y>\n"
    "  vchar pose <file> <action> <frame> --vertices --deformation automatic|live_mesh|corrections|skinning\n"
    "  vchar pose <file> <action> <frame> --indices   every mesh draw's triangle order\n"  // GAME-012
    "  vchar pose <file> <action> <frame> --vertices --indices   every draw's vertices and triangles\n"  // GAME-070
    "  vchar pose <file> <action> <frame> --control <name> <x> [<y>]\n"
    // GAME-052: a bone override as game code sets it (translate, rotate, scale, one weight).
    "  vchar pose <file> <action> <frame> --vertices --bone <node> <tx> <ty> <degrees> <sx> <sy> <weight>\n"
    "  vchar conform <reference.json> <file> [--across-platforms]\n"
    // GAME-034: attach points, clips and bounds; '-' poses the setup pose.
    "  vchar shapes <file> <action|-> <frame> [<x> <y>]\n"
    "Input files may be binary (.vchar) or JSON (.vchar.json).\n";

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

bool ends_with(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

int report(const std::string& error) {
  std::fprintf(stderr, "vchar: %s\n", error.c_str());
  return 1;
}

std::string feature_list(std::uint64_t features) {
  std::string out;
  for (unsigned bit = 0; bit < 64; ++bit) {
    if (((features >> bit) & 1u) == 0) {
      continue;
    }
    if (!out.empty()) {
      out += ", ";
    }
    const std::string_view name = feature_name(bit);
    out += name.empty() ? "bit " + std::to_string(bit) : std::string(name);
  }
  return out.empty() ? "none" : out;
}

int validate(const std::string& path) {
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(path, bytes, character, error)) {
    return report(error);
  }
  std::printf("%s: valid Vecto Character %u.%u '%.*s': %u nodes, %u slots, %u attachments, %u regions, "
              "%u actions, %u events; required features: %s; optional features: %s\n",
              path.c_str(), static_cast<unsigned>(character.format_major()),
              static_cast<unsigned>(character.format_minor()),
              static_cast<int>(character.string(character.info().name).size()),
              character.string(character.info().name).data(), character.node_count(),
              character.slot_count(), character.attachment_count(), character.region_count(),
              character.action_count(), character.event_count(),
              feature_list(character.required_features()).c_str(),
              feature_list(character.optional_features()).c_str());
  return 0;
}

int convert(const std::string& input, const std::string& output) {
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(input, bytes, character, error)) {
    return report(error);
  }
  const tools::CharacterData data = tools::decode_character(character);
  std::ofstream file(output, std::ios::binary | std::ios::trunc);
  if (!file) {
    return report("cannot write " + output);
  }
  if (ends_with(output, ".json")) {
    const std::string text = tools::write_json(data);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
  } else {
    const std::vector<std::uint8_t> encoded = tools::encode_binary(data);
    file.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
  }
  if (!file.flush()) {
    return report("cannot write " + output);
  }
  return 0;
}

int pose(const std::string& path, std::string_view action_name, std::string_view frame_text, bool vertices,
         const std::vector<std::string>& target = {},
         Deformation deformation = Deformation::automatic,  // GAME-013: deformation
         const std::vector<std::string>& control = {},  // GAME-022: control name, x [, y]
         const std::vector<std::string>& bone = {},  // GAME-052: node tx ty degrees sx sy weight
         bool draw_indices = false) {  // GAME-070: each draw's indices after its vertices
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(path, bytes, character, error)) {
    return report(error);
  }
  double frame = 0;
  const auto parsed = tools::parse_decimal(frame_text.data(), frame_text.data() + frame_text.size(), frame);
  if (parsed.ec != std::errc() || parsed.ptr != frame_text.data() + frame_text.size()) {
    return report("frame must be a number: " + std::string(frame_text));
  }
  Instance instance(character);
  if (!instance.set_action(action_name)) {
    std::string names;
    for (std::uint32_t index = 0; index < character.action_count(); ++index) {
      names += (index > 0 ? ", " : "") + std::string(character.string(character.action(index).name));
    }
    return report("no action named '" + std::string(action_name) + "' (actions: " + names + ")");
  }
  instance.set_frame(frame);
  // GAME-020: a target the game sets (node, x, y in character space).
  if (target.size() == 3 && !instance.set_target(target[0], std::stod(target[1]), std::stod(target[2]))) {
    return report("no node named '" + target[0] + "'");
  }
  instance.set_deformation(deformation);  // GAME-013
  // GAME-022: a control the game sets.
  if (control.size() == 2 && !instance.set_control(control[0], std::stod(control[1]))) {
    return report("no control named '" + control[0] + "'");
  }
  if (control.size() == 3 && !instance.set_control(control[0], std::stod(control[1]), std::stod(control[2]))) {
    return report("no control named '" + control[0] + "'");
  }
  // GAME-052: one node's translate, rotate and scale overrides, all with the same weight.
  if (bone.size() == 7) {
    const std::uint32_t node = character.find_node(bone[0]);
    const double weight = std::stod(bone[6]);
    if (node == kNone ||
        !instance.set_bone_override(node, BoneChannel::translate, std::stod(bone[1]), std::stod(bone[2]), weight) ||
        !instance.set_bone_override(node, BoneChannel::rotate, std::stod(bone[3]), 0.0, weight) ||
        !instance.set_bone_override(node, BoneChannel::scale, std::stod(bone[4]), std::stod(bone[5]), weight)) {
      return report("cannot override node '" + bone[0] + "'");
    }
  }
  Pose result;
  instance.pose(result);

  std::printf("# world transforms at frame %s of '%.*s': node a b c d tx ty\n", std::string(frame_text).c_str(),
              static_cast<int>(action_name.size()), action_name.data());
  for (std::uint32_t index = 0; index < character.node_count(); ++index) {
    const Affine& world = result.world()[index];
    const std::string_view name = character.string(character.node(index).name);
    std::printf("%.*s %s %s %s %s %s %s\n", static_cast<int>(name.size()), name.data(),
                number(world.a).c_str(), number(world.b).c_str(), number(world.c).c_str(),
                number(world.d).c_str(), number(world.tx).c_str(), number(world.ty).c_str());
  }
  if (vertices) {
    std::printf("# draws back to front: slot page blend, then vertices x y u v r g b a\n");
    for (const DrawItem& draw : result.draws()) {
      const std::string_view slot = character.string(character.slot(draw.slot).name);
      std::printf("draw %.*s page %u %s\n", static_cast<int>(slot.size()), slot.data(), draw.page,
                  std::string(blend_mode_name(draw.blend)).c_str());
      // GAME-010: a draw's vertices are consecutive; a mesh has more than a quad's four.
      std::uint32_t first = result.indices()[draw.first_index];
      std::uint32_t last = first;
      for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
        first = std::min(first, result.indices()[index]);
        last = std::max(last, result.indices()[index]);
      }
      for (std::uint32_t offset = 0; offset <= last - first; ++offset) {
        const std::uint32_t vertex_index = first + offset;
        const Vertex& vertex = result.vertices()[vertex_index];
        std::printf("  %s %s %s %s %s %s %s %s\n", number(vertex.x).c_str(), number(vertex.y).c_str(),
                    number(vertex.u).c_str(), number(vertex.v).c_str(), number(vertex.r).c_str(),
                    number(vertex.g).c_str(), number(vertex.b).c_str(), number(vertex.a).c_str());
      }
      // GAME-070: the draw's triangles, relative to its first vertex.
      if (draw_indices) {
        std::string line = "  indices";
        for (std::uint32_t index = draw.first_index; index < draw.first_index + draw.index_count; ++index) {
          line += " " + std::to_string(result.indices()[index] - first);
        }
        std::printf("%s\n", line.c_str());
      }
    }
  }
  return 0;
}

int conform(const std::string& reference_path, const std::string& path, bool across_platforms) {
  std::ifstream file(reference_path, std::ios::binary);
  if (!file) {
    return report("cannot read " + reference_path);
  }
  const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  tools::Reference reference;
  std::string error;
  if (!tools::read_reference(text, reference, error)) {
    return report(reference_path + ": " + error);
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  if (!tools::load_any(path, bytes, character, error)) {
    return report(error);
  }
  const tools::Tolerance tolerance =
      across_platforms ? tools::Tolerance::across_platforms : tools::Tolerance::same_machine;
  const tools::ConformResult result = tools::conform(reference, character, tolerance);
  if (!result.error.empty()) {
    return report(reference_path + ": " + result.error);
  }
  const std::string where = result.action.empty()
                                ? std::string("the setup pose")
                                : "frame " + number(static_cast<float>(result.frame)) + " of " + result.action;
  std::printf("%s: %zu poses, %zu values compared; largest difference %g units (%s, %s %s), allowed %g; "
              "largest matrix entry difference %g\n",
              path.c_str(), result.poses, result.values, result.largest, where.c_str(), result.element.c_str(),
              result.quantity.c_str(), result.position_limit, result.largest_linear);
  if (result.solve_values > 0) {  // GAME-011
    std::printf("%s: Live Mesh: %zu solve-mesh values compared bit for bit, %zu differ (largest %g units)\n",
                path.c_str(), result.solve_values, result.solve_differences, result.largest_solve);
  }
  if (result.drift_values > 0) {  // GAME-013
    std::printf("%s: corrections: %zu vertices compared, largest drift %g px, allowed %g (the stated drift)\n",
                path.c_str(), result.drift_values, result.largest_drift, result.drift_limit);
  }
  if (result.order_values > 0) {  // GAME-012
    std::printf("%s: In Front: %zu triangle places compared exactly, %zu differ; the poses drew %zu places "
                "otherwise from their own 32-bit In Front keys\n",
                path.c_str(), result.order_values, result.order_differences, result.order_drift);
  }
  if (!result.passed) {
    return report(std::to_string(result.failures) + " values differ beyond tolerance; first: " +
                  result.first_failure);
  }
  std::printf("%s conforms to %s\n", path.c_str(), reference_path.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.size() == 2 && args[0] == "validate") {
    return validate(args[1]);
  }
  if (args.size() == 3 && args[0] == "convert") {
    return convert(args[1], args[2]);
  }
  if ((args.size() == 4 || (args.size() == 5 && args[4] == "--vertices")) && args[0] == "pose") {
    return pose(args[1], args[2], args[3], args.size() == 5);
  }
  // GAME-020
  if (args.size() == 8 && args[0] == "pose" && args[4] == "--target") {
    return pose(args[1], args[2], args[3], false, {args[5], args[6], args[7]});
  }
  // GAME-013: the data set of meshes exported with Deformation Both.
  if (args.size() == 7 && args[0] == "pose" && args[4] == "--vertices" && args[5] == "--deformation") {
    const std::string& mode = args[6];
    // GAME-052: skinning
    if (mode != "automatic" && mode != "live_mesh" && mode != "corrections" && mode != "skinning") {
      return report("deformation must be automatic, live_mesh, corrections or skinning");
    }
    const Deformation deformation = mode == "corrections" ? Deformation::corrections
                                    : mode == "live_mesh" ? Deformation::live_mesh
                                    : mode == "skinning"  ? Deformation::skinning  // GAME-052
                                                          : Deformation::automatic;
    return pose(args[1], args[2], args[3], true, {}, deformation);
  }
  // GAME-052: a bone override.
  if (args.size() == 13 && args[0] == "pose" && args[4] == "--vertices" && args[5] == "--bone") {
    return pose(args[1], args[2], args[3], true, {}, Deformation::automatic, {},
                std::vector<std::string>(args.begin() + 6, args.end()));
  }
  // GAME-070: vertices and every draw's indices (compared with the C API sample's OBJ).
  if (args.size() == 6 && args[0] == "pose" && args[4] == "--vertices" && args[5] == "--indices") {
    return pose(args[1], args[2], args[3], true, {}, Deformation::automatic, {}, {}, true);
  }
  // GAME-012
  if (args.size() == 5 && args[0] == "pose" && args[4] == "--indices") {
    return tools::pose_indices(args[1], args[2], args[3]);
  }
  // GAME-022: a control the game sets (name, x, and y for a region).
  if ((args.size() == 7 || args.size() == 8) && args[0] == "pose" && args[4] == "--control") {
    return pose(args[1], args[2], args[3], false, {}, Deformation::automatic,
                std::vector<std::string>(args.begin() + 5, args.end()));
  }
  if ((args.size() == 3 || (args.size() == 4 && args[3] == "--across-platforms")) && args[0] == "conform") {
    return conform(args[1], args[2], args.size() == 4);
  }
  // GAME-034
  if ((args.size() == 4 || args.size() == 6) && args[0] == "shapes") {
    return tools::pose_shapes(args[1], args[2], args[3], std::vector<std::string>(args.begin() + 4, args.end()));
  }
  std::fputs(kUsage, stderr);
  return 2;
}
