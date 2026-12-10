// GAME-010: mesh attachments and linear blend skinning (runtime/spec/format.md,
// section "Mesh attachments"). Runs in the pose after the world transforms: each
// vertex is a rest position in its mesh's binding space (the carried frame of the
// mesh node) and moves with up to four weighted nodes; the share of the weights below
// 1 stays with the binding space.

#include "vecto_runtime/instance.hpp"

#include "skinning.hpp"

#include <algorithm>

namespace vecto_runtime {

void mesh_output_reserve(const Character& character, std::size_t& vertices, std::size_t& indices) noexcept {
  vertices = static_cast<std::size_t>(character.slot_count()) * 4 + character.mesh_vertex_count();
  indices = static_cast<std::size_t>(character.slot_count()) * 6 +
            static_cast<std::size_t>(character.mesh_triangle_count()) * 3;
}

void Instance::emit_mesh(Pose& out, std::uint32_t index, const AttachmentRecord& attachment) noexcept {
  // Reserved once for every mesh, so showing another mesh later does not allocate.
  if (out.vertices_.capacity() < mesh_vertex_reserve_) {
    out.vertices_.reserve(mesh_vertex_reserve_);
  }
  if (out.indices_.capacity() < mesh_index_reserve_) {
    out.indices_.reserve(mesh_index_reserve_);
  }

  ++work_.meshes;  // GAME-061
  const MeshRecord mesh = character_->mesh(attachment.data);
  const RegionRecord region = character_->region(mesh.region);
  const PageRecord page = character_->page(region.page);
  const SlotRecord slot_record = character_->slot(index);
  const SlotState& slot = slots_[index];
  const Matrix& space = carried_[mesh.node];
  const std::uint32_t skin_index = character_->mesh_skin(attachment.data);
  SkinRecord skin{kNone, 0, 0, 0};
  if (skin_index != kNone) {
    skin = character_->skin(skin_index);
    // GAME-061: gather the skin's bind matrices once instead of per vertex and influence.
    for (std::uint32_t bone = 0; bone < skin.bone_count && bone < skin_binds_.size(); ++bone) {
      const SkinBoneRecord record = character_->skin_bone(skin.first_bone + bone);
      skin_binds_[bone] = SkinBind{record.bind_a, record.bind_b, record.bind_c, record.bind_d,
                                   record.bind_tx, record.bind_ty, record.node};
    }
  }

  const auto r = static_cast<float>(slot.color[0] * mesh.color_r);
  const auto g = static_cast<float>(slot.color[1] * mesh.color_g);
  const auto b = static_cast<float>(slot.color[2] * mesh.color_b);
  const auto a = static_cast<float>(slot.color[3] * mesh.color_a);
  const double page_width = page.width;
  const double page_height = page.height;
  const double height = region.height;
  // GAME-013: a corrected mesh blends its correction shapes into offsets and is skinned; it
  // replaces the mesh solve at the same stage of the pose (corrections.cpp).
  const bool corrected = corrections_prepare(attachment.data);
  // GAME-011: a mesh that a solve mesh moves (skinned only when it also has corrections) follows its solve.
  const std::uint32_t solved = corrected ? kNone : live_mesh_prepare(attachment.data);
  // GAME-014: a mesh that a Curve Follow binding moves (never skinned, solved or corrected).
  const std::uint32_t followed = corrected || solved != kNone ? kNone : curve_follow_prepare(attachment.data);

  const auto first_vertex = static_cast<std::uint32_t>(out.vertices_.size());
  for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex) {
    const MeshVertexRecord rest = character_->mesh_vertex(mesh.first_vertex + vertex);
    // GAME-013: the rest position plus the blended correction offset.
    const double x = corrected ? rest.x + correction_offsets_[vertex * 2] : rest.x;
    const double y = corrected ? rest.y + correction_offsets_[vertex * 2 + 1] : rest.y;
    // The binding space carries the vertex where no weight moves it.
    double px = space.a * x + space.c * y + space.tx;
    double py = space.b * x + space.d * y + space.ty;
    if (skin_index != kNone) {
      const VertexWeightRecord weights = character_->vertex_weight(skin.first_weight + vertex);
      double total = 0;
      double sx = 0;
      double sy = 0;
      for (std::uint32_t influence = 0; influence < kInfluencesPerVertex; ++influence) {
        const std::uint32_t bone = influence_bone(weights, influence);
        const double weight = weights.weight[influence];
        if (bone == kUnusedInfluence || weight == 0.0) {
          continue;
        }
        // GAME-061: the skin bone's bind matrix and node, read once per mesh (the same values).
        const SkinBind& record = skin_binds_[bone];
        // Rest binding space to the bone's carried frame at rest, then the posed frame.
        const double bx = record.a * x + record.c * y + record.tx;
        const double by = record.b * x + record.d * y + record.ty;
        const Matrix& frame = carried_[record.node];
        sx += weight * (frame.a * bx + frame.c * by + frame.tx);
        sy += weight * (frame.b * bx + frame.d * by + frame.ty);
        total += weight;
      }
      const double held = std::max(0.0, 1.0 - total);
      px = sx + held * px;
      py = sy + held * py;
    }
    if (solved != kNone) {
      live_mesh_vertex(solved, vertex, px, py);  // GAME-011
    }
    if (followed != kNone) {
      curve_follow_vertex(followed, vertex, px, py);  // GAME-014
    }

    // Image texel to page texel, as for region quads (section 6.5).
    double page_x = region.x + static_cast<double>(rest.u);
    double page_y = region.y + static_cast<double>(rest.v);
    if (region.rotated != 0) {
      page_x = region.x + height - static_cast<double>(rest.v);
      page_y = region.y + static_cast<double>(rest.u);
    }
    out.vertices_.push_back(Vertex{
        static_cast<float>(px),
        static_cast<float>(py),
        static_cast<float>(page_x / page_width),
        static_cast<float>(page_y / page_height),
        r,
        g,
        b,
        a,
    });
  }

  const auto first_index = static_cast<std::uint32_t>(out.indices_.size());
  // GAME-012: a Live Mesh attachment draws in this pose's In Front order (null: as stored).
  const std::uint32_t* order = solved != kNone ? mesh_order_.order(attachment.data) : nullptr;
  for (std::uint32_t triangle = 0; triangle < mesh.triangle_count; ++triangle) {
    const std::uint32_t drawn = order != nullptr ? order[triangle] : triangle;  // GAME-012
    const MeshTriangleRecord record = character_->mesh_triangle(mesh.first_triangle + drawn);
    out.indices_.push_back(first_vertex + record.a);
    out.indices_.push_back(first_vertex + record.b);
    out.indices_.push_back(first_vertex + record.c);
  }
  out.draws_.push_back(DrawItem{index, slot.attachment, region.page, static_cast<BlendMode>(slot_record.blend),
                                first_index, mesh.triangle_count * 3});
}

}  // namespace vecto_runtime
