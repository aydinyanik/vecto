// GAME-011: validation rules of Live Mesh solve meshes (SOLV), runtime/spec/format.md
// section "SOLV". Runs after the MESH and WGHT rules.

#include "validate.hpp"

#include <cmath>
#include <initializer_list>
#include <string>
#include <string_view>

namespace vecto_runtime {

namespace {

class SolveValidator final {
 public:
  SolveValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return bindings() && bones() && meshes() && solved() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  static std::string label(std::string_view kind, std::uint32_t index) {
    return "solve " + std::string(kind) + " " + std::to_string(index);
  }

  static bool finite(std::initializer_list<double> values) noexcept {
    for (const double value : values) {
      if (!std::isfinite(value)) {
        return false;
      }
    }
    return true;
  }

  static bool unit(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
  }

  // Bindings own consecutive bones and meshes; every bone and mesh belongs to one.
  bool bindings() {
    std::uint32_t next_bone = 0;
    std::uint32_t next_mesh = 0;
    for (std::uint32_t index = 0; index < character_.solve_binding_count(); ++index) {
      const SolveBindingRecord binding = character_.solve_binding(index);
      const std::string where = label("binding", index);
      if (binding.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (binding.engine > static_cast<std::uint32_t>(SolveEngine::flexible)) {
        return fail(where + ": engine must be 0 (rigid) or 1 (flexible)");
      }
      if (binding.refinement > kMaximumRefinement) {
        return fail(where + ": refinement must be at most " + std::to_string(kMaximumRefinement));
      }
      if (binding.reserved != 0) {
        return fail(where + ": reserved must be 0");
      }
      if (binding.first_bone != next_bone || binding.first_mesh != next_mesh) {
        return fail(where + ": bones and meshes must follow those of the previous binding");
      }
      if (binding.bone_count < 1 || binding.mesh_count < 1) {
        return fail(where + ": a binding needs at least one bone and one mesh");
      }
      const std::uint64_t bone_end = static_cast<std::uint64_t>(binding.first_bone) + binding.bone_count;
      const std::uint64_t mesh_end = static_cast<std::uint64_t>(binding.first_mesh) + binding.mesh_count;
      if (bone_end > character_.solve_bone_count() || mesh_end > character_.solve_mesh_count()) {
        return fail(where + ": bones or meshes extend past their table");
      }
      if (!unit(binding.influence)) {
        return fail(where + ": influence must be within [0, 1]");
      }
      if (!finite({binding.space_a, binding.space_b, binding.space_c, binding.space_d, binding.space_tx,
                   binding.space_ty})) {
        return fail(where + ": the binding space must be finite");
      }
      const double determinant = binding.space_a * binding.space_d - binding.space_b * binding.space_c;
      if (!(std::abs(determinant) > 0.0) || !std::isfinite(1.0 / determinant)) {
        return fail(where + ": the binding space must be invertible");
      }
      next_bone = static_cast<std::uint32_t>(bone_end);
      next_mesh = static_cast<std::uint32_t>(mesh_end);
    }
    if (next_bone != character_.solve_bone_count() || next_mesh != character_.solve_mesh_count()) {
      return fail("SOLV holds bones or meshes that no binding uses");
    }
    return true;
  }

  bool bones() {
    for (std::uint32_t index = 0; index < character_.solve_bone_count(); ++index) {
      const SolveBoneRecord bone = character_.solve_bone(index);
      const std::string where = label("bone", index);
      if (bone.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (bone.reserved != 0) {
        return fail(where + ": reserved must be 0");
      }
      if (!unit(bone.influence)) {
        return fail(where + ": influence must be within [0, 1]");
      }
      if (!finite({bone.in_front, bone.bind_a, bone.bind_b, bone.bind_c, bone.bind_d, bone.bind_tx, bone.bind_ty})) {
        return fail(where + ": in_front and the bind matrix must be finite");
      }
    }
    return true;
  }

  // Every mesh's vertices, triangles, edges and pins follow the previous mesh's.
  bool meshes() {
    std::uint32_t next_vertex = 0;
    std::uint32_t next_triangle = 0;
    std::uint32_t next_edge = 0;
    std::uint32_t next_pin = 0;
    for (std::uint32_t binding_index = 0; binding_index < character_.solve_binding_count(); ++binding_index) {
      const SolveBindingRecord binding = character_.solve_binding(binding_index);
      for (std::uint32_t index = binding.first_mesh; index < binding.first_mesh + binding.mesh_count; ++index) {
        const SolveMeshRecord mesh = character_.solve_mesh(index);
        const std::string where = label("mesh", index);
        if (mesh.first_vertex != next_vertex || mesh.first_triangle != next_triangle || mesh.first_edge != next_edge ||
            mesh.first_pin != next_pin) {
          return fail(where + ": vertices, triangles, edges and pins must follow those of the previous mesh");
        }
        if (mesh.vertex_count < 3 || mesh.triangle_count < 1 || mesh.components < 1) {
          return fail(where + ": a mesh needs at least 3 vertices, 1 triangle and 1 component");
        }
        if (mesh.reserved != 0) {
          return fail(where + ": reserved must be 0");
        }
        if (!std::isfinite(mesh.spacing) || !(mesh.spacing > 0.0)) {
          return fail(where + ": spacing must be finite and greater than 0");
        }
        const std::uint64_t vertex_end = static_cast<std::uint64_t>(mesh.first_vertex) + mesh.vertex_count;
        const std::uint64_t triangle_end = static_cast<std::uint64_t>(mesh.first_triangle) + mesh.triangle_count;
        const std::uint64_t edge_end = static_cast<std::uint64_t>(mesh.first_edge) + mesh.edge_count;
        const std::uint64_t pin_end = static_cast<std::uint64_t>(mesh.first_pin) + mesh.pin_count;
        if (vertex_end > character_.solve_vertex_count() || triangle_end > character_.solve_triangle_count() ||
            edge_end > character_.solve_edge_count() || pin_end > character_.solve_pin_count()) {
          return fail(where + ": vertices, triangles, edges or pins extend past their table");
        }
        if (!vertices(where, mesh) || !triangles(where, mesh) || !edges(where, mesh) ||
            !pins(where, mesh, binding)) {
          return false;
        }
        next_vertex = static_cast<std::uint32_t>(vertex_end);
        next_triangle = static_cast<std::uint32_t>(triangle_end);
        next_edge = static_cast<std::uint32_t>(edge_end);
        next_pin = static_cast<std::uint32_t>(pin_end);
      }
    }
    if (next_vertex != character_.solve_vertex_count() || next_triangle != character_.solve_triangle_count() ||
        next_edge != character_.solve_edge_count() || next_pin != character_.solve_pin_count()) {
      return fail("SOLV holds vertices, triangles, edges or pins that no mesh uses");
    }
    return true;
  }

  bool vertices(const std::string& where, const SolveMeshRecord& mesh) {
    for (std::uint32_t index = 0; index < mesh.vertex_count; ++index) {
      const SolveVertexRecord vertex = character_.solve_vertex(mesh.first_vertex + index);
      if (!finite({vertex.x, vertex.y})) {
        return fail(where + ": vertex " + std::to_string(index) + " must be finite");
      }
      if (vertex.component >= mesh.components || vertex.reserved != 0) {
        return fail(where + ": vertex " + std::to_string(index) + " names no component of its mesh");
      }
    }
    return true;
  }

  bool triangles(const std::string& where, const SolveMeshRecord& mesh) {
    for (std::uint32_t index = 0; index < mesh.triangle_count; ++index) {
      const SolveTriangleRecord triangle = character_.solve_triangle(mesh.first_triangle + index);
      const std::string at = where + ": triangle " + std::to_string(index);
      if (triangle.a >= mesh.vertex_count || triangle.b >= mesh.vertex_count || triangle.c >= mesh.vertex_count ||
          triangle.a == triangle.b || triangle.b == triangle.c || triangle.a == triangle.c) {
        return fail(at + " must name three different vertices of its mesh");
      }
      if (!unit(triangle.stiffness)) {
        return fail(at + ": stiffness must be within [0, 1]");
      }
    }
    return true;
  }

  bool edges(const std::string& where, const SolveMeshRecord& mesh) {
    for (std::uint32_t index = 0; index < mesh.edge_count; ++index) {
      const SolveEdgeRecord edge = character_.solve_edge(mesh.first_edge + index);
      if (edge.a >= mesh.vertex_count || edge.b >= mesh.vertex_count || edge.a == edge.b) {
        return fail(where + ": edge " + std::to_string(index) + " must name two different vertices of its mesh");
      }
    }
    return true;
  }

  bool pins(const std::string& where, const SolveMeshRecord& mesh, const SolveBindingRecord& binding) {
    for (std::uint32_t index = 0; index < mesh.pin_count; ++index) {
      const SolvePinRecord pin = character_.solve_pin(mesh.first_pin + index);
      const std::string at = where + ": pin " + std::to_string(index);
      if (pin.bone >= binding.bone_count) {
        return fail(at + " names no bone of its binding");
      }
      if (pin.type != static_cast<std::uint32_t>(SolvePinType::position) &&
          pin.type != static_cast<std::uint32_t>(SolvePinType::advanced)) {
        return fail(at + ": type must be 0 (position) or 3 (advanced)");
      }
      if (pin.triangle >= mesh.triangle_count || pin.reserved != 0) {
        return fail(at + " names no triangle of its mesh");
      }
      if (!finite({pin.rest_x, pin.rest_y, pin.weight[0], pin.weight[1], pin.weight[2]})) {
        return fail(at + ": rest point and weights must be finite");
      }
    }
    return true;
  }

  // Solved meshes: in increasing mesh order, one point per vertex, never also skinned.
  bool solved() {
    std::uint32_t next_point = 0;
    for (std::uint32_t index = 0; index < character_.solved_mesh_count(); ++index) {
      const SolvedMeshRecord record = character_.solved_mesh(index);
      const std::string where = label("solved mesh", index);
      if (record.mesh >= character_.mesh_count()) {
        return fail(where + ": mesh is not a valid mesh index");
      }
      if (index > 0 && record.mesh <= character_.solved_mesh(index - 1).mesh) {
        return fail(where + ": solved meshes must be in increasing mesh order, each once");
      }
      if (record.solve >= character_.solve_mesh_count()) {
        return fail(where + ": solve is not a valid solve mesh index");
      }
      if (record.reserved != 0) {
        return fail(where + ": reserved must be 0");
      }
      // GAME-013: a mesh with corrections (export mode both) carries its fitted weights as well.
      if (character_.mesh_skin(record.mesh) != kNone && character_.mesh_corrections(record.mesh) == kNone) {
        return fail(where + ": a mesh is either skinned by weights or solved, not both");
      }
      if (record.first_point != next_point) {
        return fail(where + ": points must follow those of the previous solved mesh");
      }
      const std::uint64_t point_end =
          static_cast<std::uint64_t>(record.first_point) + character_.mesh(record.mesh).vertex_count;
      if (point_end > character_.solve_point_count()) {
        return fail(where + ": points extend past their table");
      }
      for (std::uint32_t point = record.first_point; point < point_end; ++point) {
        const SolvePointRecord at = character_.solve_point(point);
        if (!finite({at.x, at.y})) {
          return fail(where + ": point " + std::to_string(point - record.first_point) + " must be finite");
        }
      }
      next_point = static_cast<std::uint32_t>(point_end);
    }
    if (next_point != character_.solve_point_count()) {
      return fail("SOLV holds points that no solved mesh uses");
    }
    return true;
  }

  bool features() {
    if (character_.solve_binding_count() > 0 && (character_.required_features() & feature::solve_mesh) == 0) {
      return fail("the file uses feature solve_mesh but does not list it in required_features");
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool validate_solve(const Character& character, LoadStatus& status) {
  return SolveValidator(character, status).run();
}

std::uint32_t Character::mesh_solved(std::uint32_t mesh) const noexcept {
  // Solved meshes are stored in increasing mesh order (validated): a binary search finds one.
  std::uint32_t low = 0;
  std::uint32_t high = solved_meshes_.count;
  while (low < high) {
    const std::uint32_t middle = low + (high - low) / 2;
    const std::uint32_t at = solved_meshes_.get<SolvedMeshRecord>(middle).mesh;
    if (at == mesh) {
      return middle;
    }
    if (at < mesh) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return kNone;
}

}  // namespace vecto_runtime
