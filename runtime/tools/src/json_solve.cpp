// GAME-011: the "solve" member of the JSON form.
//
//   "solve": [{"node": id, "space": [a, b, c, d, tx, ty], "engine": "rigid" | "flexible",
//              "refinement": n, "influence": i,
//              "bones": [{"node": id, "influence": i, "in_front": f, "bind": [a, b, c, d, tx, ty]}, ...],
//              "meshes": [{"spacing": s, "components": n,
//                          "vertices": [[x, y, component], ...],
//                          "triangles": [[a, b, c, stiffness], ...],
//                          "edges": [[a, b], ...],
//                          "pins": [{"bone": k, "type": "position" | "advanced", "rest": [x, y],
//                                    "triangle": t, "weights": [w0, w1, w2]}, ...],
//                          "attachments": [{"attachment": id, "points": [[x, y], ...]}, ...]}, ...]}, ...]

#include "json_solve.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <utility>

namespace vecto_runtime::tools::solve_json {

namespace {

using json::Type;
using json::Value;
using IdMap = std::unordered_map<std::string, std::uint32_t>;

bool fail(Problem& problem, const Value& at, std::string message) {
  problem.at = &at;
  problem.message = std::move(message);
  return false;
}

// An object with exactly the members `names`, looked up by name.
class Object final {
 public:
  Object(const Value& value, std::string where, std::initializer_list<std::string_view> names, Problem& problem)
      : value_(value), where_(std::move(where)) {
    if (value.type != Type::object) {
      ok_ = fail(problem, value, where_ + " must be an object");
      return;
    }
    for (const auto& [name, member] : value.members) {
      if (std::find(names.begin(), names.end(), std::string_view(name)) == names.end()) {
        ok_ = fail(problem, member, where_ + ": unknown member " + name);
        return;
      }
    }
    for (const std::string_view name : names) {
      if (find(name) == nullptr) {
        ok_ = fail(problem, value, where_ + ": member " + std::string(name) + " is missing");
        return;
      }
    }
  }

  bool ok() const {
    return ok_;
  }
  const std::string& where() const {
    return where_;
  }
  const Value& operator[](std::string_view name) const {
    return *find(name);
  }

 private:
  const Value* find(std::string_view name) const {
    for (const auto& [key, member] : value_.members) {
      if (key == name) {
        return &member;
      }
    }
    return nullptr;
  }

  const Value& value_;
  std::string where_;
  bool ok_ = true;
};

bool parse(const Value& value, const std::string& where, double& out, Problem& problem) {
  if (value.type != Type::number) {
    return fail(problem, value, where + " must be a number");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = std::from_chars(begin, end, out, std::chars_format::general);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of the 64-bit float range");
  }
  return true;
}

bool parse(const Value& value, const std::string& where, float& out, Problem& problem) {
  if (value.type != Type::number) {
    return fail(problem, value, where + " must be a number");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = std::from_chars(begin, end, out, std::chars_format::general);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of the 32-bit float range");
  }
  return true;
}

bool parse(const Value& value, const std::string& where, std::uint32_t& out, Problem& problem) {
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

bool array(const Value& value, const std::string& where, Problem& problem, std::size_t count = 0) {
  if (value.type != Type::array) {
    return fail(problem, value, where + " must be an array");
  }
  if (count != 0 && value.items.size() != count) {
    return fail(problem, value, where + " must hold " + std::to_string(count) + " items");
  }
  return true;
}

bool reference(const Value& value, const std::string& where, const IdMap& ids, std::uint32_t& out, Problem& problem) {
  if (value.type != Type::string) {
    return fail(problem, value, where + " must be an id");
  }
  const auto found = ids.find(value.text);
  if (found == ids.end()) {
    return fail(problem, value, where + ": unknown id " + value.text);
  }
  out = found->second;
  return true;
}

// Six numbers of an affine map.
bool matrix(const Value& value, const std::string& where, double* out, Problem& problem) {
  if (!array(value, where, problem, 6)) {
    return false;
  }
  for (std::size_t index = 0; index < 6; ++index) {
    if (!parse(value.items[index], where, out[index], problem)) {
      return false;
    }
  }
  return true;
}

struct PendingSolved {
  std::uint32_t mesh = 0;
  std::uint32_t solve = 0;
  std::vector<SolvePointRecord> points;
};

bool read_bones(const Value& list, const std::string& where, const IdMap& node_ids, CharacterData& out,
                Problem& problem) {
  if (!array(list, where, problem)) {
    return false;
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const Object bone(list.items[index], where + "[" + std::to_string(index) + "]",
                      {"node", "influence", "in_front", "bind"}, problem);
    SolveBoneRecord record{};
    double bind[6] = {};
    if (!bone.ok() || !reference(bone["node"], bone.where() + ".node", node_ids, record.node, problem) ||
        !parse(bone["influence"], bone.where() + ".influence", record.influence, problem) ||
        !parse(bone["in_front"], bone.where() + ".in_front", record.in_front, problem) ||
        !matrix(bone["bind"], bone.where() + ".bind", bind, problem)) {
      return false;
    }
    record.bind_a = bind[0];
    record.bind_b = bind[1];
    record.bind_c = bind[2];
    record.bind_d = bind[3];
    record.bind_tx = bind[4];
    record.bind_ty = bind[5];
    out.solve_bones.push_back(record);
  }
  return true;
}

bool read_rows(const Value& list, const std::string& where, std::size_t width, Problem& problem) {
  if (!array(list, where, problem)) {
    return false;
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    if (!array(list.items[index], where + "[" + std::to_string(index) + "]", problem, width)) {
      return false;
    }
  }
  return true;
}

bool read_pins(const Value& list, const std::string& where, CharacterData& out, Problem& problem) {
  if (!array(list, where, problem)) {
    return false;
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const Object pin(list.items[index], where + "[" + std::to_string(index) + "]",
                     {"bone", "type", "rest", "triangle", "weights"}, problem);
    if (!pin.ok()) {
      return false;
    }
    SolvePinRecord record{};
    const Value& type = pin["type"];
    if (type.type == Type::string && type.text == "position") {
      record.type = static_cast<std::uint32_t>(SolvePinType::position);
    } else if (type.type == Type::string && type.text == "advanced") {
      record.type = static_cast<std::uint32_t>(SolvePinType::advanced);
    } else {
      return fail(problem, type, pin.where() + ".type must be \"position\" or \"advanced\"");
    }
    const Value& rest = pin["rest"];
    const Value& weights = pin["weights"];
    if (!parse(pin["bone"], pin.where() + ".bone", record.bone, problem) ||
        !parse(pin["triangle"], pin.where() + ".triangle", record.triangle, problem) ||
        !array(rest, pin.where() + ".rest", problem, 2) || !array(weights, pin.where() + ".weights", problem, 3) ||
        !parse(rest.items[0], pin.where() + ".rest", record.rest_x, problem) ||
        !parse(rest.items[1], pin.where() + ".rest", record.rest_y, problem)) {
      return false;
    }
    for (std::size_t k = 0; k < 3; ++k) {
      if (!parse(weights.items[k], pin.where() + ".weights", record.weight[k], problem)) {
        return false;
      }
    }
    out.solve_pins.push_back(record);
  }
  return true;
}

bool read_attachments(const Value& list, const std::string& where, const IdMap& attachment_ids, std::uint32_t solve,
                      const CharacterData& data, std::vector<PendingSolved>& pending, Problem& problem) {
  if (!array(list, where, problem)) {
    return false;
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const Object item(list.items[index], where + "[" + std::to_string(index) + "]", {"attachment", "points"}, problem);
    std::uint32_t attachment = 0;
    if (!item.ok() || !reference(item["attachment"], item.where() + ".attachment", attachment_ids, attachment, problem)) {
      return false;
    }
    if (attachment >= data.attachments.size() ||
        data.attachments[attachment].kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      return fail(problem, item["attachment"], item.where() + ".attachment must be a mesh attachment");
    }
    PendingSolved solved;
    solved.mesh = data.attachments[attachment].data;
    solved.solve = solve;
    const Value& points = item["points"];
    if (!read_rows(points, item.where() + ".points", 2, problem)) {
      return false;
    }
    for (const Value& row : points.items) {
      SolvePointRecord point{};
      if (!parse(row.items[0], item.where() + ".points", point.x, problem) ||
          !parse(row.items[1], item.where() + ".points", point.y, problem)) {
        return false;
      }
      solved.points.push_back(point);
    }
    pending.push_back(std::move(solved));
  }
  return true;
}

bool read_mesh(const Value& value, const std::string& where, const IdMap& attachment_ids, CharacterData& out,
               std::vector<PendingSolved>& pending, Problem& problem) {
  const Object mesh(value, where, {"spacing", "components", "vertices", "triangles", "edges", "pins", "attachments"},
                    problem);
  if (!mesh.ok()) {
    return false;
  }
  SolveMeshRecord record{};
  const auto solve = static_cast<std::uint32_t>(out.solve_meshes.size());
  record.first_vertex = static_cast<std::uint32_t>(out.solve_vertices.size());
  record.first_triangle = static_cast<std::uint32_t>(out.solve_triangles.size());
  record.first_edge = static_cast<std::uint32_t>(out.solve_edges.size());
  record.first_pin = static_cast<std::uint32_t>(out.solve_pins.size());
  const Value& vertices = mesh["vertices"];
  const Value& triangles = mesh["triangles"];
  const Value& edges = mesh["edges"];
  if (!parse(mesh["spacing"], where + ".spacing", record.spacing, problem) ||
      !parse(mesh["components"], where + ".components", record.components, problem) ||
      !read_rows(vertices, where + ".vertices", 3, problem) || !read_rows(triangles, where + ".triangles", 4, problem) ||
      !read_rows(edges, where + ".edges", 2, problem)) {
    return false;
  }
  for (const Value& row : vertices.items) {
    SolveVertexRecord vertex{};
    if (!parse(row.items[0], where + ".vertices", vertex.x, problem) ||
        !parse(row.items[1], where + ".vertices", vertex.y, problem) ||
        !parse(row.items[2], where + ".vertices", vertex.component, problem)) {
      return false;
    }
    out.solve_vertices.push_back(vertex);
  }
  for (const Value& row : triangles.items) {
    SolveTriangleRecord triangle{};
    if (!parse(row.items[0], where + ".triangles", triangle.a, problem) ||
        !parse(row.items[1], where + ".triangles", triangle.b, problem) ||
        !parse(row.items[2], where + ".triangles", triangle.c, problem) ||
        !parse(row.items[3], where + ".triangles", triangle.stiffness, problem)) {
      return false;
    }
    out.solve_triangles.push_back(triangle);
  }
  for (const Value& row : edges.items) {
    SolveEdgeRecord edge{};
    if (!parse(row.items[0], where + ".edges", edge.a, problem) || !parse(row.items[1], where + ".edges", edge.b, problem)) {
      return false;
    }
    out.solve_edges.push_back(edge);
  }
  if (!read_pins(mesh["pins"], where + ".pins", out, problem) ||
      !read_attachments(mesh["attachments"], where + ".attachments", attachment_ids, solve, out, pending, problem)) {
    return false;
  }
  record.vertex_count = static_cast<std::uint32_t>(out.solve_vertices.size()) - record.first_vertex;
  record.triangle_count = static_cast<std::uint32_t>(out.solve_triangles.size()) - record.first_triangle;
  record.edge_count = static_cast<std::uint32_t>(out.solve_edges.size()) - record.first_edge;
  record.pin_count = static_cast<std::uint32_t>(out.solve_pins.size()) - record.first_pin;
  out.solve_meshes.push_back(record);
  return true;
}

// --- Writing ---------------------------------------------------------------------------

std::string number(double value) {
  char buffer[40];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string integer(std::uint32_t value) {
  return std::to_string(value);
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

// A multi-line array of items already rendered for `depth` + 1, closing at `depth`.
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

using Members = std::vector<std::pair<std::string, std::string>>;

std::string object(const Members& members, int depth) {
  std::string out = "{\n";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += padding(depth + 1) + "\"" + members[index].first + "\": " + members[index].second;
    out += index + 1 < members.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "}";
}

std::string inline_object(const Members& members) {
  std::string out = "{";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += "\"" + members[index].first + "\": " + members[index].second;
    if (index + 1 < members.size()) {
      out += ", ";
    }
  }
  return out + "}";
}

std::string id(const std::vector<std::string>& ids, std::uint32_t index) {
  return index < ids.size() ? ids[index] : std::string("null");
}

std::string mesh_text(const CharacterData& data, std::uint32_t solve, const std::vector<std::string>& mesh_ids,
                      int depth) {
  const SolveMeshRecord& mesh = data.solve_meshes[solve];
  std::vector<std::string> vertices;
  for (std::uint32_t index = mesh.first_vertex; index < mesh.first_vertex + mesh.vertex_count; ++index) {
    const SolveVertexRecord& vertex = data.solve_vertices[index];
    vertices.push_back(row({number(vertex.x), number(vertex.y), integer(vertex.component)}));
  }
  std::vector<std::string> triangles;
  for (std::uint32_t index = mesh.first_triangle; index < mesh.first_triangle + mesh.triangle_count; ++index) {
    const SolveTriangleRecord& triangle = data.solve_triangles[index];
    triangles.push_back(row({integer(triangle.a), integer(triangle.b), integer(triangle.c), number(triangle.stiffness)}));
  }
  std::vector<std::string> edges;
  for (std::uint32_t index = mesh.first_edge; index < mesh.first_edge + mesh.edge_count; ++index) {
    edges.push_back(row({integer(data.solve_edges[index].a), integer(data.solve_edges[index].b)}));
  }
  std::vector<std::string> pins;
  for (std::uint32_t index = mesh.first_pin; index < mesh.first_pin + mesh.pin_count; ++index) {
    const SolvePinRecord& pin = data.solve_pins[index];
    const bool advanced = pin.type == static_cast<std::uint32_t>(SolvePinType::advanced);
    pins.push_back(inline_object({{"bone", integer(pin.bone)},
                                  {"type", advanced ? "\"advanced\"" : "\"position\""},
                                  {"rest", row({number(pin.rest_x), number(pin.rest_y)})},
                                  {"triangle", integer(pin.triangle)},
                                  {"weights", row({number(pin.weight[0]), number(pin.weight[1]), number(pin.weight[2])})}}));
  }
  std::vector<std::string> attachments;
  for (const SolvedMeshRecord& solved : data.solved_meshes) {
    if (solved.solve != solve || solved.mesh >= data.meshes.size()) {
      continue;
    }
    std::vector<std::string> points;
    const std::uint32_t count = data.meshes[solved.mesh].vertex_count;
    for (std::uint32_t index = solved.first_point; index < solved.first_point + count && index < data.solve_points.size();
         ++index) {
      points.push_back(row({number(data.solve_points[index].x), number(data.solve_points[index].y)}));
    }
    const Members members{{"attachment", id(mesh_ids, solved.mesh)}, {"points", lines(points, depth + 3)}};
    attachments.push_back(object(members, depth + 2));
  }
  const Members members{
      {"spacing", number(mesh.spacing)},
      {"components", integer(mesh.components)},
      {"vertices", lines(vertices, depth + 1)},
      {"triangles", lines(triangles, depth + 1)},
      {"edges", lines(edges, depth + 1)},
      {"pins", lines(pins, depth + 1)},
      {"attachments", lines(attachments, depth + 1)},
  };
  return object(members, depth);
}

}  // namespace

bool read_solve(const Value& solve, const IdMap& node_ids, const IdMap& attachment_ids, CharacterData& out,
                Problem& problem) {
  if (!array(solve, "solve", problem)) {
    return false;
  }
  std::vector<PendingSolved> pending;
  for (std::size_t index = 0; index < solve.items.size(); ++index) {
    const std::string where = "solve[" + std::to_string(index) + "]";
    const Object binding(solve.items[index], where,
                         {"node", "space", "engine", "refinement", "influence", "bones", "meshes"}, problem);
    if (!binding.ok()) {
      return false;
    }
    SolveBindingRecord record{};
    double space[6] = {};
    const Value& engine = binding["engine"];
    if (engine.type == Type::string && engine.text == "rigid") {
      record.engine = static_cast<std::uint32_t>(SolveEngine::rigid);
    } else if (engine.type == Type::string && engine.text == "flexible") {
      record.engine = static_cast<std::uint32_t>(SolveEngine::flexible);
    } else {
      return fail(problem, engine, where + ".engine must be \"rigid\" or \"flexible\"");
    }
    if (!reference(binding["node"], where + ".node", node_ids, record.node, problem) ||
        !matrix(binding["space"], where + ".space", space, problem) ||
        !parse(binding["refinement"], where + ".refinement", record.refinement, problem) ||
        !parse(binding["influence"], where + ".influence", record.influence, problem)) {
      return false;
    }
    record.space_a = space[0];
    record.space_b = space[1];
    record.space_c = space[2];
    record.space_d = space[3];
    record.space_tx = space[4];
    record.space_ty = space[5];
    record.first_bone = static_cast<std::uint32_t>(out.solve_bones.size());
    if (!read_bones(binding["bones"], where + ".bones", node_ids, out, problem)) {
      return false;
    }
    record.bone_count = static_cast<std::uint32_t>(out.solve_bones.size()) - record.first_bone;
    record.first_mesh = static_cast<std::uint32_t>(out.solve_meshes.size());
    const Value& meshes = binding["meshes"];
    if (!array(meshes, where + ".meshes", problem)) {
      return false;
    }
    for (std::size_t mesh = 0; mesh < meshes.items.size(); ++mesh) {
      if (!read_mesh(meshes.items[mesh], where + ".meshes[" + std::to_string(mesh) + "]", attachment_ids, out, pending,
                     problem)) {
        return false;
      }
    }
    record.mesh_count = static_cast<std::uint32_t>(out.solve_meshes.size()) - record.first_mesh;
    out.solve_bindings.push_back(record);
  }
  // Solved meshes are stored in mesh order; their points follow in that order.
  std::stable_sort(pending.begin(), pending.end(),
                   [](const PendingSolved& a, const PendingSolved& b) { return a.mesh < b.mesh; });
  for (const PendingSolved& solved : pending) {
    out.solved_meshes.push_back(
        SolvedMeshRecord{solved.mesh, solved.solve, static_cast<std::uint32_t>(out.solve_points.size()), 0});
    out.solve_points.insert(out.solve_points.end(), solved.points.begin(), solved.points.end());
  }
  return true;
}

std::string write_solve(const CharacterData& data, const std::vector<std::string>& node_ids,
                        const std::vector<std::string>& mesh_ids, int depth) {
  std::vector<std::string> items;
  for (const SolveBindingRecord& binding : data.solve_bindings) {
    std::vector<std::string> bones;
    for (std::uint32_t index = binding.first_bone; index < binding.first_bone + binding.bone_count; ++index) {
      const SolveBoneRecord& bone = data.solve_bones[index];
      bones.push_back(inline_object({{"node", id(node_ids, bone.node)},
                                     {"influence", number(bone.influence)},
                                     {"in_front", number(bone.in_front)},
                                     {"bind", row({number(bone.bind_a), number(bone.bind_b), number(bone.bind_c),
                                                   number(bone.bind_d), number(bone.bind_tx), number(bone.bind_ty)})}}));
    }
    std::vector<std::string> meshes;
    for (std::uint32_t index = binding.first_mesh; index < binding.first_mesh + binding.mesh_count; ++index) {
      meshes.push_back(mesh_text(data, index, mesh_ids, depth + 3));
    }
    const bool flexible = binding.engine == static_cast<std::uint32_t>(SolveEngine::flexible);
    const Members members{
        {"node", id(node_ids, binding.node)},
        {"space", row({number(binding.space_a), number(binding.space_b), number(binding.space_c), number(binding.space_d),
                       number(binding.space_tx), number(binding.space_ty)})},
        {"engine", flexible ? "\"flexible\"" : "\"rigid\""},
        {"refinement", integer(binding.refinement)},
        {"influence", number(binding.influence)},
        {"bones", lines(bones, depth + 2)},
        {"meshes", lines(meshes, depth + 2)},
    };
    items.push_back(object(members, depth + 1));
  }
  return lines(items, depth);
}

}  // namespace vecto_runtime::tools::solve_json
