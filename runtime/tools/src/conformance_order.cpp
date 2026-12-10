// GAME-012: the optional "order" member of a conformance reference pose.

#include "conformance_order.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vecto_runtime/mesh_order.hpp"

#include <charconv>
#include <cmath>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace vecto_runtime::tools::order_reference {

namespace {

std::string where(const json::Value& value) {
  return "line " + std::to_string(value.line) + ", column " + std::to_string(value.column);
}

const json::Value* member(const json::Value& object, std::string_view key) {
  for (const auto& [name, value] : object.members) {
    if (name == key) {
      return &value;
    }
  }
  return nullptr;
}

bool index_of(const json::Value& value, std::uint32_t& out, std::string& error) {
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = value.type == json::Type::number ? std::from_chars(begin, end, out)
                                                        : std::from_chars_result{begin, std::errc::invalid_argument};
  if (result.ec != std::errc() || result.ptr != end) {
    error = where(value) + ": a triangle index is expected";
    return false;
  }
  return true;
}

bool number_of(const json::Value& value, double& out, std::string& error) {
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = value.type == json::Type::number ? parse_decimal(begin, end, out)
                                                        : std::from_chars_result{begin, std::errc::invalid_argument};
  if (result.ec != std::errc() || result.ptr != end || !std::isfinite(out)) {
    error = where(value) + ": an In Front value is expected";
    return false;
  }
  return true;
}

// Shortest round-trip text, so the bits read back unchanged.
std::string number_text(double value) {
  char buffer[40];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

void fail(ConformResult& result, const std::string& text) {
  if (result.failures++ == 0) {
    result.first_failure = text;
  }
}

}  // namespace

bool read_order(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  const json::Value* in_front = value->type == json::Type::object ? member(*value, "in_front") : nullptr;
  const json::Value* triangles = value->type == json::Type::object ? member(*value, "triangles") : nullptr;
  if (value->members.size() != 2 || in_front == nullptr || triangles == nullptr ||
      in_front->type != json::Type::array || triangles->type != json::Type::array) {
    error = where(*value) + ": \"order\" holds exactly the arrays \"in_front\" and \"triangles\"";
    return false;
  }
  pose.order_in_front.resize(in_front->items.size());
  for (std::size_t index = 0; index < pose.order_in_front.size(); ++index) {
    if (!number_of(in_front->items[index], pose.order_in_front[index], error)) {
      return false;
    }
  }
  for (const auto& row : triangles->items) {
    if (row.type == json::Type::null) {
      pose.order.emplace_back();
      continue;
    }
    if (row.type != json::Type::array) {
      error = where(row) + ": an order row is an array of triangle indices or null";
      return false;
    }
    std::vector<std::uint32_t> order(row.items.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
      if (!index_of(row.items[index], order[index], error)) {
        return false;
      }
    }
    pose.order.emplace_back(std::move(order));
  }
  return true;
}

std::string order_text(const ReferencePose& pose) {
  if (pose.order.empty()) {
    return {};
  }
  std::string out = ",\n     \"order\": {\"in_front\": [";
  for (std::size_t index = 0; index < pose.order_in_front.size(); ++index) {
    out += (index > 0 ? ", " : "") + number_text(pose.order_in_front[index]);
  }
  out += "], \"triangles\": [";
  for (std::size_t row = 0; row < pose.order.size(); ++row) {
    out += row > 0 ? ", " : "";
    if (!pose.order[row]) {
      out += "null";
      continue;
    }
    out += "[";
    for (std::size_t index = 0; index < pose.order[row]->size(); ++index) {
      out += (index > 0 ? ", " : "") + std::to_string((*pose.order[row])[index]);
    }
    out += "]";
  }
  return out + "]}";
}

std::string shape_problem(const Reference& reference, const ReferencePose& pose) {
  if (pose.order.empty()) {
    return {};
  }
  if (pose.order.size() != reference.mesh_slots.size()) {
    return "has " + std::to_string(pose.order.size()) + " order rows; the reference lists " +
           std::to_string(reference.mesh_slots.size()) + " mesh slots";
  }
  return {};
}

void compare(const Character& character, const ReferencePose& expected, std::size_t row, const Pose& pose,
             const DrawItem& drawn, std::uint32_t first, const std::string& pose_name, ConformResult& result) {
  if (row >= expected.order.size() || !expected.order[row]) {
    return;
  }
  const std::vector<std::uint32_t>& want = *expected.order[row];
  const std::uint32_t mesh_index = character.attachment(drawn.attachment).data;
  const MeshRecord mesh = character.mesh(mesh_index);
  const std::string slot(character.string(character.slot(drawn.slot).name));
  if (want.size() != mesh.triangle_count || drawn.index_count != mesh.triangle_count * 3 ||
      expected.order_in_front.size() != character.solve_bone_count()) {
    ++result.order_differences;
    fail(result, pose_name + ": " + slot + " has " + std::to_string(want.size()) + " reference triangles and " +
                     std::to_string(expected.order_in_front.size()) + " In Front values; its mesh has " +
                     std::to_string(mesh.triangle_count) + " triangles and the character " +
                     std::to_string(character.solve_bone_count()) + " Live Mesh bones");
    return;
  }
  // Exact: the runtime's order for the In Front values Vecto used (as the solve check poses
  // the exporter's own bone maps).
  MeshOrder order;
  order.reset(character);
  order.begin_pose();
  for (std::uint32_t bone = 0; bone < character.solve_bone_count(); ++bone) {
    order.set_in_front(character.solve_bone(bone).node, expected.order_in_front[bone]);
  }
  const std::uint32_t* stacked = order.order(mesh_index);
  const std::span<const std::uint32_t> indices = pose.indices();
  for (std::uint32_t position = 0; position < want.size(); ++position) {
    ++result.order_values;
    const std::uint32_t triangle = stacked != nullptr ? stacked[position] : position;
    if (triangle != want[position]) {
      ++result.order_differences;
      fail(result, pose_name + ": " + slot + " stacks triangle " + std::to_string(triangle) + " at place " +
                       std::to_string(position) + ", the reference triangle " + std::to_string(want[position]));
    }
    // A measure: what the pose drew, from its own In Front values (32-bit track keys).
    bool drawn_same = want[position] < mesh.triangle_count;
    if (drawn_same) {
      const MeshTriangleRecord corners = character.mesh_triangle(mesh.first_triangle + want[position]);
      const std::uint32_t at = drawn.first_index + position * 3;
      drawn_same = indices[at] == first + corners.a && indices[at + 1] == first + corners.b &&
                   indices[at + 2] == first + corners.c;
    }
    if (!drawn_same) {
      ++result.order_drift;
    }
  }
}

}  // namespace vecto_runtime::tools::order_reference
