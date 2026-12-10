#include "vecto_runtime_tools/conformance.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "conformance_mesh.hpp"  // GAME-010
#include "conformance_solve.hpp"  // GAME-011
#include "conformance_order.hpp"  // GAME-012
#include "conformance_sequence.hpp"  // GAME-033
#include "conformance_draw_order.hpp"  // GAME-035
#include "conformance_corrections.hpp"  // GAME-013
#include "vecto_runtime/controls_format.hpp"  // GAME-022: the path tolerance
#include "json_value.hpp"
#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <system_error>
#include <unordered_map>

namespace vecto_runtime::tools {

namespace {

constexpr std::string_view kReferenceTag = "vecto-character-conformance";

// --- Reading -----------------------------------------------------------------------

const json::Value* member(const json::Value& object, std::string_view key) {
  for (const auto& [name, value] : object.members) {
    if (name == key) {
      return &value;
    }
  }
  return nullptr;
}

std::string where(const json::Value& value) {
  return "line " + std::to_string(value.line) + ", column " + std::to_string(value.column);
}

bool number_of(const json::Value& value, double& out, std::string& error) {
  if (value.type != json::Type::number) {
    error = where(value) + ": a number is expected";
    return false;
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = parse_decimal(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end || !std::isfinite(out)) {
    error = where(value) + ": the number " + value.text + " is out of range";
    return false;
  }
  return true;
}

template <std::size_t N>
bool row_of(const json::Value& value, std::array<double, N>& out, std::string& error) {
  if (value.type != json::Type::array || value.items.size() != N) {
    error = where(value) + ": an array of " + std::to_string(N) + " numbers is expected";
    return false;
  }
  for (std::size_t index = 0; index < N; ++index) {
    if (!number_of(value.items[index], out[index], error)) {
      return false;
    }
  }
  return true;
}

bool id_list(const json::Value* value, std::string_view key, std::vector<std::string>& out,
             std::string& error) {
  if (value == nullptr || value->type != json::Type::array) {
    error = "\"" + std::string(key) + "\" must be an array of ids";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type != json::Type::string) {
      error = where(item) + ": an id string is expected";
      return false;
    }
    out.push_back(item.text);
  }
  return true;
}

bool only_members(const json::Value& object, std::initializer_list<std::string_view> known,
                  std::string& error) {
  for (const auto& [name, value] : object.members) {
    if (std::find(known.begin(), known.end(), name) == known.end()) {
      error = where(value) + ": unknown member \"" + name + "\"";
      return false;
    }
  }
  return true;
}

// GAME-030: {"action": name, "frame": f, "duration": seconds, "elapsed": seconds}.
bool read_mix(const json::Value& value, ReferencePose& pose, std::string& error) {
  if (value.type != json::Type::object || !only_members(value, {"action", "frame", "duration", "elapsed"}, error)) {
    if (error.empty()) {
      error = where(value) + ": \"mix\" is an object";
    }
    return false;
  }
  const json::Value* action = member(value, "action");
  const json::Value* frame = member(value, "frame");
  const json::Value* duration = member(value, "duration");
  const json::Value* elapsed = member(value, "elapsed");
  if (action == nullptr || frame == nullptr || duration == nullptr || elapsed == nullptr ||
      action->type != json::Type::string || action->text.empty()) {
    error = where(value) + ": \"mix\" has an action name, \"frame\", \"duration\" and \"elapsed\"";
    return false;
  }
  ReferenceMix mix;
  mix.action = action->text;
  if (!number_of(*frame, mix.frame, error) || !number_of(*duration, mix.duration, error) ||
      !number_of(*elapsed, mix.elapsed, error)) {
    return false;
  }
  pose.mix = mix;
  return true;
}

bool read_pose(const json::Value& value, ReferencePose& pose, std::string& error) {
  if (value.type != json::Type::object) {
    error = where(value) + ": a pose object is expected";
    return false;
  }
  if (!only_members(value, {"action", "frame", "world", "corners", "mix" /* GAME-030 */,
                            "vertices", "outlines" /* GAME-010 */, "solve" /* GAME-011 */,
                            "order" /* GAME-012 */, "cels" /* GAME-033 */, "skin" /* GAME-032 */,
                            "slot_order" /* GAME-035 */},
                    error)) {
    return false;
  }
  const json::Value* action = member(value, "action");
  const json::Value* frame = member(value, "frame");
  const json::Value* world = member(value, "world");
  const json::Value* corners = member(value, "corners");
  if (action == nullptr || frame == nullptr || world == nullptr || corners == nullptr) {
    error = where(value) + ": a pose has \"action\", \"frame\", \"world\" and \"corners\"";
    return false;
  }
  if (action->type == json::Type::string && !action->text.empty()) {
    pose.action = action->text;
  } else if (action->type != json::Type::null) {
    error = where(*action) + ": \"action\" is an action name or null";
    return false;
  }
  if (!number_of(*frame, pose.frame, error)) {
    return false;
  }
  // GAME-030: the optional crossfade.
  if (const json::Value* mix = member(value, "mix")) {
    if (!read_mix(*mix, pose, error)) {
      return false;
    }
  }
  // GAME-032: the optional skin.
  if (const json::Value* skin = member(value, "skin")) {
    if (skin->type == json::Type::string && !skin->text.empty()) {
      pose.skin = skin->text;
    } else if (skin->type == json::Type::null) {
      pose.skin = std::string();
    } else {
      error = where(*skin) + ": \"skin\" is a skin name or null";
      return false;
    }
  }
  if (world->type != json::Type::array || corners->type != json::Type::array) {
    error = where(value) + ": \"world\" and \"corners\" are arrays";
    return false;
  }
  for (const auto& item : world->items) {
    std::array<double, 6> row{};
    if (!row_of(item, row, error)) {
      return false;
    }
    pose.world.push_back(row);
  }
  for (const auto& item : corners->items) {
    if (item.type == json::Type::null) {
      pose.corners.emplace_back();
      continue;
    }
    std::array<double, 8> row{};
    if (!row_of(item, row, error)) {
      return false;
    }
    pose.corners.emplace_back(row);
  }
  // GAME-010: render vertices and drawn outlines of mesh slots (optional).
  return mesh_reference::read_vertices(member(value, "vertices"), pose, error) &&
         mesh_reference::read_outlines(member(value, "outlines"), pose, error) &&
         solve_reference::read_solve(member(value, "solve"), pose, error) &&  // GAME-011 (optional)
         order_reference::read_order(member(value, "order"), pose, error) &&  // GAME-012 (optional)
         sequence_reference::read_cels(member(value, "cels"), pose, error) &&  // GAME-033 (optional)
         draw_order_reference::read_slot_order(member(value, "slot_order"), pose, error);  // GAME-035 (optional)
}

// --- Writing -----------------------------------------------------------------------

std::string quoted(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char code[8];
      std::snprintf(code, sizeof(code), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += code;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string number_text(double value) {
  if (value == 0) {
    return "0";
  }
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

template <std::size_t N>
std::string row_text(const std::array<double, N>& row) {
  std::string out = "[";
  for (std::size_t index = 0; index < N; ++index) {
    out += (index > 0 ? ", " : "") + number_text(row[index]);
  }
  return out + "]";
}

std::string id_list_text(const std::vector<std::string>& ids) {
  std::string out = "[";
  for (std::size_t index = 0; index < ids.size(); ++index) {
    out += (index > 0 ? ", " : "") + quoted(ids[index]);
  }
  return out + "]";
}

// --- Comparing ---------------------------------------------------------------------

std::string frame_text(double frame) {
  if (frame == std::floor(frame) && std::abs(frame) < 1e9) {
    return std::to_string(static_cast<long long>(frame));
  }
  return number_text(frame);
}

std::string pose_name(const ReferencePose& pose) {
  if (pose.action.empty()) {
    return "the setup pose";
  }
  // GAME-030: a crossfade pose names both actions.
  if (pose.mix) {
    return "frame " + frame_text(pose.frame) + " of " + pose.action + " crossfading to " + pose.mix->action;
  }
  return "frame " + frame_text(pose.frame) + " of " + pose.action;
}

// GAME-030: the crossfade of a reference pose through the mixer: the pose's action on
// track 0, then the mix action started with its crossfade, both advanced by the elapsed
// seconds to their frames.
void play_crossfade(const Character& character, Mixer& mixer, const ReferencePose& pose) {
  const std::uint32_t from = character.find_action(pose.action);
  const std::uint32_t to = character.find_action(pose.mix->action);
  const double from_rate = character.action(from).frame_rate;
  const double to_rate = character.action(to).frame_rate;
  mixer.play(0, from, 0.0);
  mixer.set_track_time(0, pose.frame / from_rate - pose.mix->elapsed);
  mixer.play(0, to, pose.mix->duration);
  mixer.set_track_time(0, pose.mix->frame / to_rate - pose.mix->elapsed);
  mixer.advance(pose.mix->elapsed);
}

class Comparison final {
 public:
  explicit Comparison(ConformResult& result) : result_(result) {}

  void position(const ReferencePose& pose, std::string_view element, const std::string& quantity, double expected,
                double actual, bool path = false) {
    const double difference = std::abs(actual - expected);
    ++result_.values;
    // GAME-022: a position a Path Follow places is compared within the path tolerance.
    if (path) {
      ++result_.path_values;
      result_.largest_path = std::max(result_.largest_path, difference);
      if (!(difference <= result_.position_limit + result_.path_limit)) {
        fail(pose, element, quantity, difference, result_.position_limit + result_.path_limit);
      }
      return;
    }
    if (difference > result_.largest || result_.element.empty()) {
      result_.largest = difference;
      result_.action = pose.action;
      result_.frame = pose.frame;
      result_.element = element;
      result_.quantity = quantity;
    }
    if (!(difference <= result_.position_limit)) {
      fail(pose, element, quantity, difference, result_.position_limit);
    }
  }

  void linear(const ReferencePose& pose, std::string_view element, const std::string& quantity, double expected,
              double actual, double tolerance, bool path = false) {
    const double difference = std::abs(actual - expected);
    // GAME-022: a rotation a Path Follow places is compared within the path's turn tolerance.
    const double limit = tolerance * std::max(1.0, std::abs(expected)) + (path ? kPathTurnTolerance : 0.0);
    ++result_.values;
    result_.largest_linear = std::max(result_.largest_linear, difference);
    if (!(difference <= limit)) {
      fail(pose, element, quantity, difference, limit);
    }
  }

  void missing(const ReferencePose& pose, std::string_view element, bool drawn) {
    ++result_.values;
    if (result_.failures++ == 0) {
      result_.first_failure = pose_name(pose) + ": " + std::string(element) +
                              (drawn ? " is drawn by the runtime but not in the reference"
                                     : " is not drawn by the runtime");
    }
  }

 private:
  void fail(const ReferencePose& pose, std::string_view element, const std::string& quantity, double difference,
            double limit) {
    if (result_.failures++ == 0) {
      result_.first_failure = pose_name(pose) + ": " + std::string(element) + " " + quantity + " differs by " +
                              number_text(difference) + " (allowed " + number_text(limit) + ")";
    }
  }

  ConformResult& result_;
};

double extent_of(const Reference& reference) {
  double extent = 0;
  for (const auto& pose : reference.poses) {
    for (const auto& row : pose.world) {
      extent = std::max({extent, std::abs(row[4]), std::abs(row[5])});
    }
    for (const auto& row : pose.corners) {
      if (row) {
        for (const double value : *row) {
          extent = std::max(extent, std::abs(value));
        }
      }
    }
    extent = std::max(extent, mesh_reference::vertices_extent(pose));  // GAME-010
  }
  return extent;
}

}  // namespace

bool read_reference(std::string_view text, Reference& out, std::string& error) {
  out = {};
  json::Value root;
  if (!json::parse(text, root, error)) {
    return false;
  }
  if (root.type != json::Type::object) {
    error = "the reference is a JSON object";
    return false;
  }
  if (!only_members(root,
                    {"reference", "version", "character", "nodes", "slots", "mesh_slots", "mesh_outlines" /* GAME-010 */,
                     "sequence_slots" /* GAME-033 */, "poses"},
                    error)) {
    return false;
  }
  const json::Value* tag = member(root, "reference");
  const json::Value* version = member(root, "version");
  if (tag == nullptr || tag->type != json::Type::string || tag->text != kReferenceTag) {
    error = "not a conformance reference (\"reference\": \"" + std::string(kReferenceTag) + "\" is missing)";
    return false;
  }
  if (version == nullptr || version->type != json::Type::number || version->text != "1") {
    error = "unsupported reference version (this tool reads version 1)";
    return false;
  }
  if (const json::Value* character = member(root, "character")) {
    if (character->type != json::Type::string) {
      error = where(*character) + ": \"character\" is a name";
      return false;
    }
    out.character = character->text;
  }
  if (!id_list(member(root, "nodes"), "nodes", out.nodes, error) ||
      !id_list(member(root, "slots"), "slots", out.slots, error)) {
    return false;
  }
  // GAME-010: slots showing a mesh attachment (optional).
  if (!mesh_reference::read_mesh_slots(member(root, "mesh_slots"), out.mesh_slots, error) ||
      !mesh_reference::read_mesh_outlines(member(root, "mesh_outlines"), out.mesh_outlines, error)) {
    return false;
  }
  // GAME-033: slots showing a sequence attachment (optional).
  if (!sequence_reference::read_sequence_slots(member(root, "sequence_slots"), out.sequence_slots, error)) {
    return false;
  }
  const json::Value* poses = member(root, "poses");
  if (poses == nullptr || poses->type != json::Type::array) {
    error = "\"poses\" must be an array";
    return false;
  }
  for (const auto& item : poses->items) {
    ReferencePose pose;
    if (!read_pose(item, pose, error)) {
      return false;
    }
    out.poses.push_back(std::move(pose));
  }
  return true;
}

std::string write_reference(const Reference& reference) {
  std::string out = "{\n";
  out += "  \"reference\": " + quoted(kReferenceTag) + ",\n";
  out += "  \"version\": 1,\n";
  out += "  \"character\": " + quoted(reference.character) + ",\n";
  out += "  \"nodes\": " + id_list_text(reference.nodes) + ",\n";
  out += "  \"slots\": " + id_list_text(reference.slots) + ",\n";
  out += mesh_reference::mesh_slots_text(reference);     // GAME-010
  out += mesh_reference::mesh_outlines_text(reference);  // GAME-010
  out += sequence_reference::sequence_slots_text(reference);  // GAME-033
  out += "  \"poses\": [";
  for (std::size_t index = 0; index < reference.poses.size(); ++index) {
    const ReferencePose& pose = reference.poses[index];
    out += index > 0 ? ",\n" : "\n";
    out += "    {\"action\": " + (pose.action.empty() ? std::string("null") : quoted(pose.action));
    out += ", \"frame\": " + number_text(pose.frame);
    // GAME-030: the optional crossfade.
    if (pose.mix) {
      out += ", \"mix\": {\"action\": " + quoted(pose.mix->action) + ", \"frame\": " + number_text(pose.mix->frame) +
             ", \"duration\": " + number_text(pose.mix->duration) + ", \"elapsed\": " +
             number_text(pose.mix->elapsed) + "}";
    }
    // GAME-032: the optional skin.
    if (pose.skin) {
      out += ", \"skin\": " + (pose.skin->empty() ? std::string("null") : quoted(*pose.skin));
    }
    out += ",\n";
    out += "     \"world\": [";
    for (std::size_t row = 0; row < pose.world.size(); ++row) {
      out += (row > 0 ? ", " : "") + row_text(pose.world[row]);
    }
    out += "],\n     \"corners\": [";
    for (std::size_t row = 0; row < pose.corners.size(); ++row) {
      out += row > 0 ? ", " : "";
      out += pose.corners[row] ? row_text(*pose.corners[row]) : std::string("null");
    }
    out += "]";
    out += mesh_reference::vertices_text(reference, pose);  // GAME-010
    out += mesh_reference::outlines_text(reference, pose);  // GAME-010
    out += solve_reference::solve_text(pose);              // GAME-011
    out += order_reference::order_text(pose);              // GAME-012
    out += sequence_reference::cels_text(reference, pose);  // GAME-033
    out += draw_order_reference::slot_order_text(pose);     // GAME-035
    out += "}";
  }
  out += reference.poses.empty() ? "]\n}\n" : "\n  ]\n}\n";
  return out;
}

double tolerance_value(Tolerance tolerance) noexcept {
  return tolerance == Tolerance::same_machine ? 1e-6 : 1e-4;
}

ConformResult conform(const Reference& reference, const Character& character, Tolerance tolerance) {
  ConformResult result;
  std::unordered_map<std::string_view, std::uint32_t> node_index;
  std::unordered_map<std::string_view, std::uint32_t> slot_index;
  for (std::uint32_t index = 0; index < character.node_count(); ++index) {
    node_index.emplace(character.string(character.node(index).id), index);
  }
  for (std::uint32_t index = 0; index < character.slot_count(); ++index) {
    slot_index.emplace(character.string(character.slot(index).id), index);
  }
  std::vector<std::uint32_t> nodes;
  std::vector<std::uint32_t> slots;
  for (const auto& id : reference.nodes) {
    const auto found = node_index.find(id);
    if (found == node_index.end()) {
      result.error = "the character has no node with id " + id;
      return result;
    }
    nodes.push_back(found->second);
  }
  for (const auto& id : reference.slots) {
    const auto found = slot_index.find(id);
    if (found == slot_index.end()) {
      result.error = "the character has no slot with id " + id;
      return result;
    }
    slots.push_back(found->second);
  }
  // GAME-010: slots showing mesh attachments, compared vertex by vertex.
  std::vector<std::uint32_t> mesh_slots;
  for (const auto& id : reference.mesh_slots) {
    const auto found = slot_index.find(id);
    if (found == slot_index.end()) {
      result.error = "the character has no slot with id " + id;
      return result;
    }
    mesh_slots.push_back(found->second);
  }
  // GAME-033: slots showing sequence attachments, compared by the frame they show.
  std::vector<std::uint32_t> sequence_slots;
  if (!sequence_reference::resolve_slots(reference, character, sequence_slots, result.error)) {
    return result;
  }
  for (const auto& pose : reference.poses) {
    if (pose.vertices.size() != mesh_slots.size()) {  // GAME-010
      result.error = pose_name(pose) + " has " + std::to_string(pose.vertices.size()) +
                     " vertex rows; the reference lists " + std::to_string(mesh_slots.size()) + " mesh slots";
      return result;
    }
    const std::size_t outline_rows = reference.mesh_outlines.empty() ? 0 : mesh_slots.size();  // GAME-010
    if (reference.mesh_outlines.size() != outline_rows || pose.outlines.size() != outline_rows) {
      result.error = pose_name(pose) + ": outline rows do not match the mesh slots";
      return result;
    }
    if (pose.world.size() != nodes.size() || pose.corners.size() != slots.size()) {
      result.error = pose_name(pose) + " has " + std::to_string(pose.world.size()) + " world rows and " +
                     std::to_string(pose.corners.size()) + " corner rows; the reference lists " +
                     std::to_string(nodes.size()) + " nodes and " + std::to_string(slots.size()) + " slots";
      return result;
    }
    if (!pose.action.empty() && character.find_action(pose.action) == kNone) {
      result.error = "the character has no action named " + pose.action;
      return result;
    }
    // GAME-030: a crossfade needs both actions.
    if (pose.mix && (pose.action.empty() || character.find_action(pose.mix->action) == kNone)) {
      result.error = pose.action.empty() ? std::string("a crossfade pose has no action to fade from")
                                         : "the character has no action named " + pose.mix->action;
      return result;
    }
    // GAME-032: a named skin exists.
    if (pose.skin && !pose.skin->empty() && Instance(character).find_skin(*pose.skin) == kNone) {
      result.error = "the character has no skin named " + *pose.skin;
      return result;
    }
    // GAME-011: Live Mesh entries fit the character's bindings.
    if (const std::string problem = solve_reference::shape_problem(character, pose); !problem.empty()) {
      result.error = pose_name(pose) + " " + problem;
      return result;
    }
    // GAME-012: one order row per mesh slot.
    if (const std::string problem = order_reference::shape_problem(reference, pose); !problem.empty()) {
      result.error = pose_name(pose) + " " + problem;
      return result;
    }
  }

  const double unit = tolerance_value(tolerance);
  result.position_limit = unit * std::max(1.0, extent_of(reference));
  Comparison compare(result);
  // GAME-022: nodes a Path Follow entry places, with everything below them.
  std::vector<bool> on_path(character.node_count(), false);
  for (std::uint32_t index = 0; index < character.constraint_count(); ++index) {
    if (character.constraint(index).kind == kConstraintKindPathFollow) {
      on_path[character.constraint(index).owner] = true;
      result.path_limit = kPathFlatteningTolerance;
    }
  }
  for (std::uint32_t node = 0; node < character.node_count(); ++node) {
    const std::uint32_t parent = character.node(node).parent;
    on_path[node] = on_path[node] || (parent != kNone && on_path[parent]);
  }
  Instance instance(character);
  Pose pose;
  LiveMeshSolver solver(character);  // GAME-011: the bitwise solve-mesh comparison
  std::vector<std::uint32_t> first_vertex(character.slot_count(), kNone);
  static constexpr const char* kCorner[8] = {"corner 1 x", "corner 1 y", "corner 2 x", "corner 2 y",
                                             "corner 3 x", "corner 3 y", "corner 4 x", "corner 4 y"};
  // GAME-021: stateful constraints step forward at the reference's own step: a pose that
  // follows the previous one of the same action (no crossfade) at a later frame advances
  // them by the frame difference; any other pose starts them at rest (spec section 14.6).
  const ReferencePose* previous = nullptr;
  for (const auto& expected : reference.poses) {
    // GAME-021: see above.
    const bool follows = previous != nullptr && !previous->mix && !expected.mix && !expected.action.empty() &&
                         expected.action == previous->action && expected.frame > previous->frame;
    if (follows) {
      const double rate = character.action(character.find_action(expected.action)).frame_rate;
      instance.secondary_motion().advance((expected.frame - previous->frame) / rate);
    } else {
      instance.secondary_motion().reset();
    }
    previous = &expected;
    if (expected.action.empty()) {
      instance.set_action_index(kNone);
    } else {
      instance.set_action(expected.action);
    }
    instance.set_frame(expected.frame);
    // GAME-032: the pose's skin, else the setup skin.
    if (expected.skin) {
      (void)instance.set_skin(*expected.skin);
    } else {
      instance.reset_skins();
    }
    // GAME-030: a crossfade pose plays through the mixer; the others leave it inactive.
    instance.mixer().clear();
    if (expected.mix) {
      play_crossfade(character, instance.mixer(), expected);
    }
    instance.pose(pose);
    ++result.poses;
    sequence_reference::compare_cels(character, instance, sequence_slots, expected, pose_name(expected),
                                     result);  // GAME-033
    draw_order_reference::compare_slot_order(instance, slots, expected, pose_name(expected), result);  // GAME-035

    for (std::size_t row = 0; row < nodes.size(); ++row) {
      const Affine& actual = pose.world()[nodes[row]];
      const auto& want = expected.world[row];
      const std::string_view name = character.string(character.node(nodes[row]).name);
      compare.linear(expected, name, "a", want[0], actual.a, unit, on_path[nodes[row]]);  // GAME-022
      compare.linear(expected, name, "b", want[1], actual.b, unit, on_path[nodes[row]]);
      compare.linear(expected, name, "c", want[2], actual.c, unit, on_path[nodes[row]]);
      compare.linear(expected, name, "d", want[3], actual.d, unit, on_path[nodes[row]]);
      compare.position(expected, name, "tx", want[4], actual.tx, on_path[nodes[row]]);  // GAME-022
      compare.position(expected, name, "ty", want[5], actual.ty, on_path[nodes[row]]);
    }

    std::fill(first_vertex.begin(), first_vertex.end(), kNone);
    for (const DrawItem& draw : pose.draws()) {
      if (character.attachment(draw.attachment).kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
        continue;  // GAME-010: compared with the "vertices" rows below
      }
      first_vertex[draw.slot] = pose.indices()[draw.first_index];
    }
    for (std::size_t row = 0; row < slots.size(); ++row) {
      const std::string_view name = character.string(character.slot(slots[row]).name);
      const std::uint32_t first = first_vertex[slots[row]];
      const auto& want = expected.corners[row];
      if (!want || first == kNone) {
        if (want.has_value() != (first != kNone)) {
          compare.missing(expected, name, first != kNone);
        }
        continue;
      }
      for (std::size_t corner = 0; corner < 4; ++corner) {
        const Vertex& vertex = pose.vertices()[first + corner];
        const bool path = on_path[character.slot(slots[row]).node];  // GAME-022
        compare.position(expected, name, kCorner[corner * 2], (*want)[corner * 2], vertex.x, path);
        compare.position(expected, name, kCorner[corner * 2 + 1], (*want)[corner * 2 + 1], vertex.y, path);
      }
    }

    // GAME-010: render vertices of mesh slots, in mesh order (they are emitted
    // consecutively, from the draw's smallest index).
    for (std::size_t row = 0; row < mesh_slots.size(); ++row) {
      const std::string_view name = character.string(character.slot(mesh_slots[row]).name);
      const DrawItem* drawn = nullptr;
      for (const DrawItem& draw : pose.draws()) {
        if (draw.slot == mesh_slots[row] &&
            character.attachment(draw.attachment).kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
          drawn = &draw;
        }
      }
      const auto& want = expected.vertices[row];
      if (!want || drawn == nullptr) {
        if (want.has_value() != (drawn != nullptr)) {
          compare.missing(expected, name, drawn != nullptr);
        }
        continue;
      }
      const MeshRecord mesh = character.mesh(character.attachment(drawn->attachment).data);
      if (want->size() != static_cast<std::size_t>(mesh.vertex_count) * 2) {
        result.error = pose_name(expected) + ": " + std::string(name) + " has " + std::to_string(want->size() / 2) +
                       " reference vertices; its mesh has " + std::to_string(mesh.vertex_count);
        return result;
      }
      std::uint32_t first = pose.indices()[drawn->first_index];
      for (std::uint32_t index = 0; index < drawn->index_count; ++index) {
        first = std::min(first, pose.indices()[drawn->first_index + index]);
      }
      // GAME-013: a corrected mesh is compared against the drift its file states.
      const bool corrected = corrections_reference::compare_mesh(
          character, instance, character.attachment(drawn->attachment).data,
          pose.vertices().subspan(first, mesh.vertex_count), *want, pose_name(expected), name, result);
      for (std::uint32_t vertex = 0; !corrected && vertex < mesh.vertex_count; ++vertex) {
        const Vertex& actual = pose.vertices()[first + vertex];
        const std::string label = "vertex " + std::to_string(vertex);
        compare.position(expected, name, label + " x", (*want)[vertex * 2], actual.x);
        compare.position(expected, name, label + " y", (*want)[vertex * 2 + 1], actual.y);
      }
      // GAME-012: the triangle order, exactly.
      order_reference::compare(character, expected, row, pose, *drawn, first, pose_name(expected), result);
      // GAME-010: what Vecto draws against what the mesh draws (a measure).
      if (!reference.mesh_outlines.empty() && expected.outlines[row]) {
        const double difference = mesh_reference::outline_difference(
            character, mesh, pose.vertices().subspan(first, mesh.vertex_count), reference.mesh_outlines[row],
            *expected.outlines[row]);
        if (difference > result.largest_outline || result.outline_element.empty()) {
          result.largest_outline = difference;
          result.outline_action = expected.action;
          result.outline_frame = expected.frame;
          result.outline_element = name;
        }
      }
    }
    // GAME-011: solve-mesh vertices from the exporter's own bone maps, bit for bit.
    solve_reference::compare(character, expected, pose_name(expected), solver, tolerance, result);
    // GAME-013: export mode both: the corrections of meshes drawn as Live Mesh above.
    corrections_reference::compare_both(character, instance, mesh_slots, expected.vertices, pose_name(expected),
                                        result);
  }
  result.passed = result.failures == 0;
  return result;
}

}  // namespace vecto_runtime::tools
