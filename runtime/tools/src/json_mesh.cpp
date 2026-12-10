// GAME-010: the arrays of a mesh attachment in the JSON form.
//
//   "vertices":  [[x, y, u, v], ...]          rest position in the binding space, image texel
//   "triangles": [[a, b, c], ...]             vertex indices of the mesh
//   "bones":     [{"node": id, "bind": [a, b, c, d, tx, ty]}, ...]   empty: no weights
//   "weights":   [[bone, weight, ...], ...]   one row per vertex, 0 to 4 pairs; empty
//                                             exactly when "bones" is empty

#include "json_mesh.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <charconv>
#include <initializer_list>
#include <system_error>

namespace vecto_runtime::tools::mesh_json {

namespace {

using json::Type;
using json::Value;

bool fail(Problem& problem, const Value& at, std::string message) {
  problem.at = &at;
  problem.message = std::move(message);
  return false;
}

bool parse_number(const Value& value, const std::string& where, float& out, Problem& problem) {
  if (value.type != Type::number) {
    return fail(problem, value, where + " must be a number");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = parse_decimal(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of the 32-bit float range");
  }
  return true;
}

bool parse_index(const Value& value, const std::string& where, std::uint32_t& out, Problem& problem) {
  if (value.type != Type::number || value.text.find_first_of(".eE") != std::string::npos) {
    return fail(problem, value, where + " must be an integer");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = std::from_chars(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of range");
  }
  return true;
}

// An array of `count` numbers (count 0: any even length up to 8, for weight rows).
bool numbers(const Value& value, const std::string& where, std::size_t count, Problem& problem) {
  if (value.type != Type::array) {
    return fail(problem, value, where + " must be an array");
  }
  if (count != 0 && value.items.size() != count) {
    return fail(problem, value, where + " must hold " + std::to_string(count) + " numbers");
  }
  return true;
}

std::string number_text(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string row(std::initializer_list<std::string> items) {
  std::string out = "[";
  bool first = true;
  for (const std::string& item : items) {
    if (!first) {
      out += ", ";
    }
    out += item;
    first = false;
  }
  return out + "]";
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

// A multi-line array of one-line items, closing at `depth`.
std::string lines(const std::vector<std::string>& items, int depth) {
  if (items.empty()) {
    return "[]";
  }
  std::string out = "[\n";
  for (std::size_t index = 0; index < items.size(); ++index) {
    out += padding(depth + 1) + items[index];
    out += index + 1 < items.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "]";
}

}  // namespace

bool read_mesh(const Value& vertices, const Value& triangles, const Value& bones, const Value& weights,
               const std::unordered_map<std::string, std::uint32_t>& node_ids, const std::string& where,
               MeshRecord mesh, CharacterData& out, Problem& problem) {
  if (vertices.type != Type::array || triangles.type != Type::array || bones.type != Type::array ||
      weights.type != Type::array) {
    return fail(problem, vertices, where + ": vertices, triangles, bones and weights must be arrays");
  }
  mesh.first_vertex = static_cast<std::uint32_t>(out.mesh_vertices.size());
  mesh.vertex_count = static_cast<std::uint32_t>(vertices.items.size());
  mesh.first_triangle = static_cast<std::uint32_t>(out.mesh_triangles.size());
  mesh.triangle_count = static_cast<std::uint32_t>(triangles.items.size());
  for (std::size_t index = 0; index < vertices.items.size(); ++index) {
    const Value& item = vertices.items[index];
    const std::string at = where + ".vertices[" + std::to_string(index) + "]";
    MeshVertexRecord vertex{};
    if (!numbers(item, at, 4, problem) || !parse_number(item.items[0], at, vertex.x, problem) ||
        !parse_number(item.items[1], at, vertex.y, problem) || !parse_number(item.items[2], at, vertex.u, problem) ||
        !parse_number(item.items[3], at, vertex.v, problem)) {
      return false;
    }
    out.mesh_vertices.push_back(vertex);
  }
  for (std::size_t index = 0; index < triangles.items.size(); ++index) {
    const Value& item = triangles.items[index];
    const std::string at = where + ".triangles[" + std::to_string(index) + "]";
    MeshTriangleRecord triangle{};
    if (!numbers(item, at, 3, problem) || !parse_index(item.items[0], at, triangle.a, problem) ||
        !parse_index(item.items[1], at, triangle.b, problem) || !parse_index(item.items[2], at, triangle.c, problem)) {
      return false;
    }
    out.mesh_triangles.push_back(triangle);
  }
  const auto mesh_index = static_cast<std::uint32_t>(out.meshes.size());
  out.meshes.push_back(mesh);

  if (bones.items.empty() != weights.items.empty() ||
      (!bones.items.empty() && weights.items.size() != vertices.items.size())) {
    return fail(problem, weights, where + ": weights hold one row per vertex exactly when bones are listed");
  }
  if (bones.items.empty()) {
    return true;
  }
  SkinRecord skin{mesh_index, static_cast<std::uint32_t>(out.skin_bones.size()),
                  static_cast<std::uint32_t>(bones.items.size()), static_cast<std::uint32_t>(out.vertex_weights.size())};
  for (std::size_t index = 0; index < bones.items.size(); ++index) {
    const Value& item = bones.items[index];
    const std::string at = where + ".bones[" + std::to_string(index) + "]";
    if (item.type != Type::object || item.members.size() != 2 || item.members[0].first != "node" ||
        item.members[1].first != "bind") {
      return fail(problem, item, at + " must be {\"node\": id, \"bind\": [a, b, c, d, tx, ty]}");
    }
    const Value& node = item.members[0].second;
    const Value& bind = item.members[1].second;
    if (node.type != Type::string) {
      return fail(problem, node, at + ".node must be a node id");
    }
    const auto found = node_ids.find(node.text);
    if (found == node_ids.end()) {
      return fail(problem, node, at + ".node names no node: '" + node.text + "'");
    }
    SkinBoneRecord record{};
    record.node = found->second;
    float* fields[6] = {&record.bind_a, &record.bind_b, &record.bind_c, &record.bind_d, &record.bind_tx, &record.bind_ty};
    if (!numbers(bind, at + ".bind", 6, problem)) {
      return false;
    }
    for (std::size_t field = 0; field < 6; ++field) {
      if (!parse_number(bind.items[field], at + ".bind", *fields[field], problem)) {
        return false;
      }
    }
    out.skin_bones.push_back(record);
  }
  for (std::size_t index = 0; index < weights.items.size(); ++index) {
    const Value& item = weights.items[index];
    const std::string at = where + ".weights[" + std::to_string(index) + "]";
    if (!numbers(item, at, 0, problem)) {
      return false;
    }
    if (item.items.size() % 2 != 0 || item.items.size() > 2 * kInfluencesPerVertex) {
      return fail(problem, item, at + " must hold up to four bone and weight pairs");
    }
    VertexWeightRecord record{};
    record.bones = 0xFFFFFFFFu;
    for (std::size_t pair = 0; pair < item.items.size() / 2; ++pair) {
      std::uint32_t bone = 0;
      if (!parse_index(item.items[pair * 2], at, bone, problem) ||
          !parse_number(item.items[pair * 2 + 1], at, record.weight[pair], problem)) {
        return false;
      }
      if (bone >= bones.items.size()) {
        return fail(problem, item.items[pair * 2], at + " names bone " + std::to_string(bone) + ", which is not listed");
      }
      const auto shift = static_cast<std::uint32_t>(pair * 8);
      record.bones = (record.bones & ~(0xFFu << shift)) | (bone << shift);
    }
    out.vertex_weights.push_back(record);
  }
  out.skins.push_back(skin);
  return true;
}

std::vector<std::pair<std::string_view, std::string>> write_mesh_arrays(const CharacterData& data, std::uint32_t mesh,
                                                                        const std::vector<std::string>& node_ids,
                                                                        int depth) {
  const MeshRecord& record = data.meshes.at(mesh);
  std::vector<std::string> vertices;
  for (std::uint32_t index = 0; index < record.vertex_count; ++index) {
    const MeshVertexRecord& vertex = data.mesh_vertices.at(record.first_vertex + index);
    vertices.push_back(
        row({number_text(vertex.x), number_text(vertex.y), number_text(vertex.u), number_text(vertex.v)}));
  }
  std::vector<std::string> triangles;
  for (std::uint32_t index = 0; index < record.triangle_count; ++index) {
    const MeshTriangleRecord& triangle = data.mesh_triangles.at(record.first_triangle + index);
    triangles.push_back(
        row({std::to_string(triangle.a), std::to_string(triangle.b), std::to_string(triangle.c)}));
  }
  std::vector<std::string> bones;
  std::vector<std::string> weights;
  for (const SkinRecord& skin : data.skins) {
    if (skin.mesh != mesh) {
      continue;
    }
    for (std::uint32_t index = 0; index < skin.bone_count; ++index) {
      const SkinBoneRecord& bone = data.skin_bones.at(skin.first_bone + index);
      const std::string node = bone.node < node_ids.size() ? node_ids[bone.node] : std::string("null");
      bones.push_back("{\"node\": " + node + ", \"bind\": " +
                      row({number_text(bone.bind_a), number_text(bone.bind_b), number_text(bone.bind_c),
                           number_text(bone.bind_d), number_text(bone.bind_tx), number_text(bone.bind_ty)}) +
                      "}");
    }
    for (std::uint32_t index = 0; index < record.vertex_count; ++index) {
      const VertexWeightRecord& weight = data.vertex_weights.at(skin.first_weight + index);
      std::string text = "[";
      for (std::uint32_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
        const std::uint32_t bone = influence_bone(weight, slot);
        if (bone == kUnusedInfluence) {
          break;
        }
        text += (slot == 0 ? "" : ", ") + std::to_string(bone) + ", " + number_text(weight.weight[slot]);
      }
      weights.push_back(text + "]");
    }
    break;
  }
  return {
      {"vertices", lines(vertices, depth)},
      {"triangles", lines(triangles, depth)},
      {"bones", lines(bones, depth)},
      {"weights", lines(weights, depth)},
  };
}

}  // namespace vecto_runtime::tools::mesh_json
