// GAME-011: the optional "solve" member of a conformance reference pose.

#include "conformance_solve.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <system_error>
#include <vector>

namespace vecto_runtime::tools::solve_reference {

namespace {

std::string where(const json::Value& value) {
  return "line " + std::to_string(value.line) + ", column " + std::to_string(value.column);
}

// Shortest round-trip text; keeps the sign of zero, so the bits read back unchanged.
std::string number_text(double value) {
  char buffer[40];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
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
    error = where(value) + ": the number is out of range";
    return false;
  }
  return true;
}

const json::Value* member(const json::Value& object, std::string_view key) {
  for (const auto& [name, value] : object.members) {
    if (name == key) {
      return &value;
    }
  }
  return nullptr;
}

bool numbers(const json::Value& value, std::vector<double>& out, std::string& error) {
  if (value.type != json::Type::array) {
    error = where(value) + ": an array of numbers is expected";
    return false;
  }
  out.resize(value.items.size());
  for (std::size_t index = 0; index < out.size(); ++index) {
    if (!number_of(value.items[index], out[index], error)) {
      return false;
    }
  }
  return true;
}

std::string row_text(const double* values, std::size_t count) {
  std::string out = "[";
  for (std::size_t index = 0; index < count; ++index) {
    out += (index > 0 ? ", " : "") + number_text(values[index]);
  }
  return out + "]";
}

}  // namespace

bool read_solve(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"solve\" must be an array";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type != json::Type::object || item.members.size() != 2) {
      error = where(item) + ": a solve entry holds exactly \"maps\" and \"vertices\"";
      return false;
    }
    const json::Value* maps = member(item, "maps");
    const json::Value* vertices = member(item, "vertices");
    if (maps == nullptr || vertices == nullptr || maps->type != json::Type::array ||
        vertices->type != json::Type::array) {
      error = where(item) + ": a solve entry holds the arrays \"maps\" and \"vertices\"";
      return false;
    }
    ReferenceSolve entry;
    std::vector<double> row;
    for (const auto& map : maps->items) {
      if (!numbers(map, row, error)) {
        return false;
      }
      if (row.size() != 6) {
        error = where(map) + ": a map holds a, b, c, d, tx, ty";
        return false;
      }
      std::array<double, 6> values{};
      std::copy(row.begin(), row.end(), values.begin());
      entry.maps.push_back(values);
    }
    for (const auto& mesh : vertices->items) {
      if (!numbers(mesh, row, error)) {
        return false;
      }
      entry.vertices.push_back(row);
    }
    pose.solve.push_back(std::move(entry));
  }
  return true;
}

std::string solve_text(const ReferencePose& pose) {
  if (pose.solve.empty()) {
    return {};
  }
  std::string out = ",\n     \"solve\": [";
  for (std::size_t index = 0; index < pose.solve.size(); ++index) {
    const ReferenceSolve& entry = pose.solve[index];
    out += index > 0 ? ", " : "";
    out += "{\"maps\": [";
    for (std::size_t map = 0; map < entry.maps.size(); ++map) {
      out += (map > 0 ? ", " : "") + row_text(entry.maps[map].data(), 6);
    }
    out += "], \"vertices\": [";
    for (std::size_t mesh = 0; mesh < entry.vertices.size(); ++mesh) {
      out += (mesh > 0 ? ", " : "") + row_text(entry.vertices[mesh].data(), entry.vertices[mesh].size());
    }
    out += "]}";
  }
  return out + "]";
}

std::string shape_problem(const Character& character, const ReferencePose& pose) {
  if (pose.solve.empty()) {
    return {};
  }
  if (pose.solve.size() != character.solve_binding_count()) {
    return "has " + std::to_string(pose.solve.size()) + " solve entries; the character has " +
           std::to_string(character.solve_binding_count()) + " Live Mesh bindings";
  }
  for (std::uint32_t binding = 0; binding < character.solve_binding_count(); ++binding) {
    const SolveBindingRecord record = character.solve_binding(binding);
    const ReferenceSolve& entry = pose.solve[binding];
    if (entry.maps.size() != record.bone_count || entry.vertices.size() != record.mesh_count) {
      return "solve entry " + std::to_string(binding) + " does not match its binding's bones and meshes";
    }
    for (std::uint32_t mesh = 0; mesh < record.mesh_count; ++mesh) {
      if (entry.vertices[mesh].size() != static_cast<std::size_t>(character.solve_mesh(record.first_mesh + mesh).vertex_count) * 2) {
        return "solve entry " + std::to_string(binding) + " has a vertex row of the wrong length";
      }
    }
  }
  return {};
}

void compare(const Character& character, const ReferencePose& pose, const std::string& pose_name,
             LiveMeshSolver& solver, Tolerance tolerance, ConformResult& result) {
  std::vector<LiveMeshMap> maps;
  for (std::uint32_t binding = 0; binding < pose.solve.size(); ++binding) {
    const ReferenceSolve& entry = pose.solve[binding];
    maps.clear();
    for (const auto& map : entry.maps) {
      maps.push_back(LiveMeshMap{map[0], map[1], map[2], map[3], map[4], map[5]});
    }
    solver.solve(binding, maps);
    const SolveBindingRecord record = character.solve_binding(binding);
    for (std::uint32_t mesh = 0; mesh < record.mesh_count; ++mesh) {
      const std::vector<double>& want = entry.vertices[mesh];
      for (std::uint32_t vertex = 0; vertex * 2 < want.size(); ++vertex) {
        double actual[2] = {};
        solver.solved_vertex(record.first_mesh + mesh, vertex, actual[0], actual[1]);
        for (std::size_t axis = 0; axis < 2; ++axis) {
          const double expected = want[vertex * 2 + axis];
          const double difference = std::abs(actual[axis] - expected);
          ++result.solve_values;
          result.largest_solve = std::max(result.largest_solve, difference);
          const bool same = std::bit_cast<std::uint64_t>(actual[axis]) == std::bit_cast<std::uint64_t>(expected);
          if (!same) {
            ++result.solve_differences;
          }
          const bool fails = tolerance == Tolerance::same_machine ? !same : !(difference <= result.position_limit);
          if (fails && result.failures++ == 0) {
            result.first_failure = pose_name + ": solve mesh " + std::to_string(record.first_mesh + mesh) + " vertex " +
                                   std::to_string(vertex) + (axis == 0 ? " x" : " y") + " is " +
                                   number_text(actual[axis]) + ", the reference " + number_text(expected);
          }
        }
      }
    }
  }
}

}  // namespace vecto_runtime::tools::solve_reference
