// GAME-010: validation rules of mesh attachments (MESH) and their weights (WGHT),
// runtime/spec/format.md sections "MESH" and "WGHT".

#include "validate.hpp"

#include <bit>
#include <cmath>
#include <string>
#include <string_view>

namespace vecto_runtime {

namespace {

class MeshValidator final {
 public:
  MeshValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return attachments() && meshes() && skins() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  static bool in_range(float value, float minimum, float maximum) noexcept {
    return std::isfinite(value) && value >= minimum && value <= maximum;
  }

  std::string label(std::string_view kind, std::uint32_t index) const {
    return std::string(kind) + " " + std::to_string(index);
  }

  // Mesh attachments use the mesh records in order: the n-th one has data = n, and
  // every mesh record is used exactly once.
  bool attachments() {
    std::uint32_t used = 0;
    for (std::uint32_t index = 0; index < character_.attachment_count(); ++index) {
      const AttachmentRecord attachment = character_.attachment(index);
      if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
        continue;
      }
      if (attachment.data != used || used >= character_.mesh_count()) {
        return fail(label("attachment", index) + ": data must be the next unused mesh record");
      }
      ++used;
    }
    if (used != character_.mesh_count()) {
      return fail("MESH holds mesh records that no attachment uses");
    }
    return true;
  }

  bool meshes() {
    std::uint32_t next_vertex = 0;
    std::uint32_t next_triangle = 0;
    for (std::uint32_t index = 0; index < character_.mesh_count(); ++index) {
      const MeshRecord mesh = character_.mesh(index);
      const std::string where = label("mesh", index);
      if (mesh.region >= character_.region_count()) {
        return fail(where + ": region is not a valid region index");
      }
      if (mesh.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (mesh.first_vertex != next_vertex || mesh.first_triangle != next_triangle) {
        return fail(where + ": vertices and triangles must follow those of the previous mesh");
      }
      if (mesh.vertex_count < 3 || mesh.triangle_count < 1) {
        return fail(where + ": a mesh needs at least 3 vertices and 1 triangle");
      }
      const std::uint64_t vertex_end = static_cast<std::uint64_t>(mesh.first_vertex) + mesh.vertex_count;
      const std::uint64_t triangle_end = static_cast<std::uint64_t>(mesh.first_triangle) + mesh.triangle_count;
      if (vertex_end > character_.mesh_vertex_count() || triangle_end > character_.mesh_triangle_count()) {
        return fail(where + ": vertices or triangles extend past their table");
      }
      if (!in_range(mesh.color_r, 0, 1) || !in_range(mesh.color_g, 0, 1) || !in_range(mesh.color_b, 0, 1) ||
          !in_range(mesh.color_a, 0, 1)) {
        return fail(where + ": color channels must be within [0, 1]");
      }
      const RegionRecord region = character_.region(mesh.region);
      const auto width = static_cast<float>(region.width);
      const auto height = static_cast<float>(region.height);
      for (std::uint32_t vertex = mesh.first_vertex; vertex < vertex_end; ++vertex) {
        const MeshVertexRecord record = character_.mesh_vertex(vertex);
        if (!std::isfinite(record.x) || !std::isfinite(record.y)) {
          return fail(where + ": vertex " + std::to_string(vertex - mesh.first_vertex) + " is not finite");
        }
        if (!in_range(record.u, 0, width) || !in_range(record.v, 0, height)) {
          return fail(where + ": vertex " + std::to_string(vertex - mesh.first_vertex) +
                      " lies outside its region's image");
        }
      }
      for (std::uint32_t triangle = mesh.first_triangle; triangle < triangle_end; ++triangle) {
        const MeshTriangleRecord record = character_.mesh_triangle(triangle);
        const std::uint32_t count = mesh.vertex_count;
        if (record.a >= count || record.b >= count || record.c >= count || record.a == record.b ||
            record.b == record.c || record.a == record.c) {
          return fail(where + ": triangle " + std::to_string(triangle - mesh.first_triangle) +
                      " needs three different vertices of the mesh");
        }
      }
      next_vertex = static_cast<std::uint32_t>(vertex_end);
      next_triangle = static_cast<std::uint32_t>(triangle_end);
    }
    if (next_vertex != character_.mesh_vertex_count() || next_triangle != character_.mesh_triangle_count()) {
      return fail("MESH holds vertices or triangles that no mesh uses");
    }
    return true;
  }

  bool skins() {
    std::uint32_t next_bone = 0;
    std::uint32_t next_weight = 0;
    for (std::uint32_t index = 0; index < character_.skin_count(); ++index) {
      const SkinRecord skin = character_.skin(index);
      const std::string where = label("skin", index);
      if (skin.mesh >= character_.mesh_count()) {
        return fail(where + ": mesh is not a valid mesh index");
      }
      if (index > 0 && skin.mesh <= character_.skin(index - 1).mesh) {
        return fail(where + ": skins must be stored in increasing mesh order, one per mesh");
      }
      if (skin.first_bone != next_bone || skin.first_weight != next_weight) {
        return fail(where + ": bones and weights must follow those of the previous skin");
      }
      if (skin.bone_count < 1 || skin.bone_count > kMaximumSkinBones) {
        return fail(where + ": a skin has 1 to 255 bones");
      }
      const MeshRecord mesh = character_.mesh(skin.mesh);
      const std::uint64_t bone_end = static_cast<std::uint64_t>(skin.first_bone) + skin.bone_count;
      const std::uint64_t weight_end = static_cast<std::uint64_t>(skin.first_weight) + mesh.vertex_count;
      if (bone_end > character_.skin_bone_count() || weight_end > character_.vertex_weight_count()) {
        return fail(where + ": bones or weights extend past their table");
      }
      for (std::uint32_t bone = skin.first_bone; bone < bone_end; ++bone) {
        const SkinBoneRecord record = character_.skin_bone(bone);
        if (record.node >= character_.node_count()) {
          return fail(where + ": bone " + std::to_string(bone - skin.first_bone) + " is not a valid node index");
        }
        const float bind[6] = {record.bind_a, record.bind_b,  record.bind_c,
                               record.bind_d, record.bind_tx, record.bind_ty};
        for (const float value : bind) {
          if (!std::isfinite(value)) {
            return fail(where + ": bone " + std::to_string(bone - skin.first_bone) + " has a bind matrix that is not finite");
          }
        }
      }
      for (std::uint32_t weight = skin.first_weight; weight < weight_end; ++weight) {
        if (!vertex_weight(where + ": vertex " + std::to_string(weight - skin.first_weight),
                           character_.vertex_weight(weight), skin.bone_count)) {
          return false;
        }
      }
      next_bone = static_cast<std::uint32_t>(bone_end);
      next_weight = static_cast<std::uint32_t>(weight_end);
    }
    if (next_bone != character_.skin_bone_count() || next_weight != character_.vertex_weight_count()) {
      return fail("WGHT holds bones or weights that no skin uses");
    }
    return true;
  }

  bool vertex_weight(const std::string& where, const VertexWeightRecord& record, std::uint32_t bone_count) {
    double total = 0;
    bool unused_seen = false;
    for (std::uint32_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
      const std::uint32_t bone = influence_bone(record, slot);
      const float weight = record.weight[slot];
      if (bone == kUnusedInfluence) {
        if (std::bit_cast<std::uint32_t>(weight) != 0) {
          return fail(where + ": an unused influence must have weight 0");
        }
        unused_seen = true;
        continue;
      }
      if (unused_seen) {
        return fail(where + ": used influences must come before unused ones");
      }
      if (bone >= bone_count) {
        return fail(where + ": influence " + std::to_string(slot) + " names no bone of its skin");
      }
      for (std::uint32_t other = 0; other < slot; ++other) {
        if (influence_bone(record, other) == bone) {
          return fail(where + ": two influences name the same bone");
        }
      }
      if (!in_range(weight, 0, 1)) {
        return fail(where + ": weights must be within [0, 1]");
      }
      total += weight;
    }
    if (total > 1.00001) {
      return fail(where + ": weights total more than 1");
    }
    return true;
  }

  bool features() {
    std::uint64_t used = 0;
    if (character_.mesh_count() > 0) {
      used |= feature::mesh_attachments;
    }
    if (character_.skin_count() > 0) {
      used |= feature::weights;
    }
    const std::uint64_t missing = used & ~character_.required_features();
    for (unsigned bit = 0; bit < 64; ++bit) {
      if ((missing >> bit) & 1u) {
        return fail("the file uses feature " + std::string(feature_name(bit)) +
                    " but does not list it in required_features");
      }
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool validate_meshes(const Character& character, LoadStatus& status) {
  return MeshValidator(character, status).run();
}

std::uint32_t Character::mesh_skin(std::uint32_t mesh) const noexcept {
  // Skins are stored in increasing mesh order (validated), so a binary search finds one.
  std::uint32_t low = 0;
  std::uint32_t high = skins_.count;
  while (low < high) {
    const std::uint32_t middle = low + (high - low) / 2;
    const std::uint32_t at = skins_.get<SkinRecord>(middle).mesh;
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
