// GAME-014: Curve Follow (runtime/spec/format.md, sections "CFOL" and "Curve Follow"). A
// followed mesh bends along its binding's Bone route: in the pose order after the world
// transforms, the route's posed pivots and last tip are read from the bones' joint frames in
// the binding space, the spine is built with the shared solver code (runtime/solver,
// rig_curve_follow.hpp, the functions Vecto's Rig Binding runs) and every render vertex's
// rest point is mapped through it. No allocation per pose once the scratch is sized.

#include "vecto_runtime/instance.hpp"

#include "validate.hpp"

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

namespace vecto_runtime {

namespace {

class FollowValidator final {
 public:
  FollowValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return bindings() && meshes() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  static std::string label(std::string_view kind, std::uint32_t index) {
    return "curve follow " + std::string(kind) + " " + std::to_string(index);
  }

  bool bindings() {
    std::uint32_t next_bone = 0;
    for (std::uint32_t index = 0; index < character_.follow_binding_count(); ++index) {
      const FollowBindingRecord record = character_.follow_binding(index);
      const std::string where = label("binding", index);
      if (record.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (record.reserved != 0) {
        return fail(where + ": reserved must be 0");
      }
      if (record.first_bone != next_bone || record.bone_count == 0 || record.bone_count > kMaximumFollowBones ||
          record.bone_count > character_.follow_bone_count() - next_bone) {
        return fail(where + ": bones must follow the previous binding's, 1 to 64 of them");
      }
      next_bone += record.bone_count;
      const double numbers[] = {record.start_width, record.end_width, record.space_a,  record.space_b,
                                record.space_c,     record.space_d,   record.space_tx, record.space_ty};
      for (const double number : numbers) {
        if (!std::isfinite(number)) {
          return fail(where + ": widths and space must be finite");
        }
      }
      if (!(record.influence >= 0.0 && record.influence <= 1.0)) {
        return fail(where + ": influence must be 0 to 1");
      }
      if (!(std::abs(record.space_a * record.space_d - record.space_b * record.space_c) > 0.0)) {
        return fail(where + ": the space must be invertible");
      }
      for (std::uint32_t b = record.first_bone; b < record.first_bone + record.bone_count; ++b) {
        if (!bone(b)) {
          return false;
        }
        for (std::uint32_t other = record.first_bone; other < b; ++other) {
          if (character_.follow_bone(other).node == character_.follow_bone(b).node) {
            return fail(label("bone", b) + ": a route names each bone once");
          }
        }
      }
    }
    if (next_bone != character_.follow_bone_count()) {
      return fail("curve follow: every bone record belongs to a binding");
    }
    return true;
  }

  bool bone(std::uint32_t index) {
    const FollowBoneRecord record = character_.follow_bone(index);
    const std::string where = label("bone", index);
    if (record.node >= character_.node_count() ||
        character_.node(record.node).kind != static_cast<std::uint32_t>(NodeKind::bone)) {
      return fail(where + ": node must be a bone");
    }
    if (record.reserved != 0) {
      return fail(where + ": reserved must be 0");
    }
    const double numbers[] = {record.rest_x,  record.rest_y,  record.rest_angle, record.rest_length,
                              record.pivot_x, record.pivot_y, record.length};
    for (const double number : numbers) {
      if (!std::isfinite(number)) {
        return fail(where + ": values must be finite");
      }
    }
    if (!(record.rest_length > 0.0) || !(record.length >= 0.0)) {
      return fail(where + ": rest_length must be positive and length not negative");
    }
    return true;
  }

  bool meshes() {
    std::uint32_t next_point = 0;
    for (std::uint32_t index = 0; index < character_.followed_mesh_count(); ++index) {
      const FollowedMeshRecord record = character_.followed_mesh(index);
      const std::string where = label("mesh", index);
      if (record.mesh >= character_.mesh_count()) {
        return fail(where + ": mesh is not a valid mesh index");
      }
      if (index > 0 && record.mesh <= character_.followed_mesh(index - 1).mesh) {
        return fail(where + ": followed meshes must be in increasing mesh order, each once");
      }
      if (record.binding >= character_.follow_binding_count()) {
        return fail(where + ": binding is not a valid curve follow binding");
      }
      if (record.reserved != 0) {
        return fail(where + ": reserved must be 0");
      }
      if (character_.mesh_skin(record.mesh) != kNone || character_.mesh_solved(record.mesh) != kNone ||
          character_.mesh_corrections(record.mesh) != kNone) {
        return fail(where + ": a followed mesh has no skin, no solve mesh and no corrections");
      }
      const std::uint32_t count = character_.mesh(record.mesh).vertex_count;
      if (record.first_point != next_point || count > character_.follow_point_count() - next_point) {
        return fail(where + ": its points must follow the previous mesh's, one per vertex");
      }
      for (std::uint32_t p = next_point; p < next_point + count; ++p) {
        const FollowPointRecord point = character_.follow_point(p);
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
          return fail(where + ": points must be finite");
        }
      }
      next_point += count;
    }
    if (next_point != character_.follow_point_count()) {
      return fail("curve follow: every point belongs to a followed mesh");
    }
    return true;
  }

  bool features() {
    const bool used = character_.follow_binding_count() > 0 || character_.followed_mesh_count() > 0;
    if (used && (character_.required_features() & feature::curve_follow) == 0) {
      return fail("the file uses feature curve_follow but does not list it in required_features");
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool validate_curve_follow(const Character& character, LoadStatus& status) {
  return FollowValidator(character, status).run();
}

std::uint32_t Character::mesh_followed(std::uint32_t mesh) const noexcept {
  // Followed meshes are stored in increasing mesh order (validated): a binary search finds one.
  std::uint32_t low = 0;
  std::uint32_t high = followed_meshes_.count;
  while (low < high) {
    const std::uint32_t middle = low + (high - low) / 2;
    const std::uint32_t at = followed_meshes_.get<FollowedMeshRecord>(middle).mesh;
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

void Instance::init_curve_follow() {
  std::uint32_t largest = 0;
  for (std::uint32_t index = 0; index < character_->follow_binding_count(); ++index) {
    largest = std::max(largest, character_->follow_binding(index).bone_count);
  }
  if (largest == 0) {
    return;
  }
  const std::size_t joints = static_cast<std::size_t>(largest) + 1;
  follow_bones_.reserve(largest);
  follow_joints_.reserve(largest);
  follow_posed_.reserve(joints);
  for (auto* spine : {&follow_.rest, &follow_.posed}) {
    spine->joints.reserve(joints);
    spine->before.reserve(joints);
    spine->after.reserve(joints);
    spine->start.reserve(largest);
  }
  follow_.width.reserve(largest);
  // Where every render vertex sits on its binding's rest spine: the rest spine is the same in
  // every pose, so each point is located once here and only mapped per pose (bit for bit the
  // same as map_rig_curve_follow).
  follow_located_.assign(character_->follow_point_count(), vecto::core::RigCurvePoint{});
  for (std::uint32_t index = 0; index < character_->followed_mesh_count(); ++index) {
    const FollowedMeshRecord followed = character_->followed_mesh(index);
    const FollowBindingRecord binding = character_->follow_binding(followed.binding);
    follow_bones_.clear();
    follow_joints_.clear();
    follow_posed_.clear();
    for (std::uint32_t k = binding.first_bone; k < binding.first_bone + binding.bone_count; ++k) {
      const FollowBoneRecord bone = character_->follow_bone(k);
      const NodeRecord record = character_->node(bone.node);
      follow_bones_.push_back({{bone.rest_x, bone.rest_y}, bone.rest_angle, bone.rest_length});
      follow_joints_.push_back({static_cast<double>(record.joint_sharpness), static_cast<double>(record.joint_bias),
                                static_cast<double>(record.preserve_area),
                                static_cast<double>(record.max_width_change)});
      follow_posed_.push_back({bone.rest_x, bone.rest_y});
    }
    follow_posed_.push_back(follow_posed_.back());  // the posed spine does not matter for locating
    if (vecto::core::build_rig_curve_follow(follow_bones_, follow_posed_, follow_joints_, binding.start_width,
                                            binding.end_width, binding.influence,
                                            follow_) != vecto::core::RigCurveProblem::none) {
      continue;  // prepare refuses the same route at every pose
    }
    const std::uint32_t count = character_->mesh(followed.mesh).vertex_count;
    for (std::uint32_t point = followed.first_point; point < followed.first_point + count; ++point) {
      const FollowPointRecord rest = character_->follow_point(point);
      follow_located_[point] = vecto::core::locate_rig_curve_follow({rest.x, rest.y}, follow_);
    }
  }
}

std::uint32_t Instance::curve_follow_prepare(std::uint32_t mesh) noexcept {
  if (character_->followed_mesh_count() == 0) {
    return kNone;
  }
  const std::uint32_t followed = character_->mesh_followed(mesh);
  if (followed == kNone) {
    return kNone;
  }
  const FollowBindingRecord binding = character_->follow_binding(character_->followed_mesh(followed).binding);
  // The posed binding space: its node's carried frame times the stored offset.
  const Matrix& node = carried_[binding.node];
  const Matrix space{node.a * binding.space_a + node.c * binding.space_b,
                     node.b * binding.space_a + node.d * binding.space_b,
                     node.a * binding.space_c + node.c * binding.space_d,
                     node.b * binding.space_c + node.d * binding.space_d,
                     node.a * binding.space_tx + node.c * binding.space_ty + node.tx,
                     node.b * binding.space_tx + node.d * binding.space_ty + node.ty};
  const double determinant = space.a * space.d - space.b * space.c;
  if (!std::isfinite(determinant) || !(std::abs(determinant) > 0.0)) {
    return kNone;  // a collapsed space draws the mesh on its node, as at rest
  }
  const Matrix inverse{space.d / determinant,
                       -space.b / determinant,
                       -space.c / determinant,
                       space.a / determinant,
                       -(space.d * space.tx - space.c * space.ty) / determinant,
                       -(-space.b * space.tx + space.a * space.ty) / determinant};
  // A point of a bone's joint frame, in the binding space now.
  const auto in_space = [&inverse](const Matrix& frame, double x, double y) {
    const double wx = frame.a * x + frame.c * y + frame.tx;
    const double wy = frame.b * x + frame.d * y + frame.ty;
    return vecto::core::Point{inverse.a * wx + inverse.c * wy + inverse.tx, inverse.b * wx + inverse.d * wy + inverse.ty};
  };
  follow_bones_.clear();
  follow_joints_.clear();
  follow_posed_.clear();
  for (std::uint32_t k = binding.first_bone; k < binding.first_bone + binding.bone_count; ++k) {
    const FollowBoneRecord bone = character_->follow_bone(k);
    const NodeRecord record = character_->node(bone.node);
    const NodeState& state = nodes_[bone.node];
    follow_bones_.push_back({{bone.rest_x, bone.rest_y}, bone.rest_angle, bone.rest_length});
    follow_joints_.push_back({static_cast<double>(record.joint_sharpness), static_cast<double>(record.joint_bias),
                              state.preserve_area, state.max_width_change});
    follow_posed_.push_back(in_space(joint_[bone.node], bone.pivot_x, bone.pivot_y));
    if (k + 1 == binding.first_bone + binding.bone_count) {
      // The last tip: the Bone's length along its axis, stretched.
      follow_posed_.push_back(in_space(joint_[bone.node], bone.pivot_x + bone.length * state.stretch, bone.pivot_y));
    }
  }
  const auto problem = vecto::core::build_rig_curve_follow(follow_bones_, follow_posed_, follow_joints_,
                                                           binding.start_width, binding.end_width, binding.influence,
                                                           follow_);
  if (problem != vecto::core::RigCurveProblem::none) {
    return kNone;
  }
  follow_space_ = space;
  ++work_.follow_spines;
  return followed;
}

void Instance::curve_follow_vertex(std::uint32_t followed, std::uint32_t vertex, double& x, double& y) const noexcept {
  const std::uint32_t index = character_->followed_mesh(followed).first_point + vertex;
  const FollowPointRecord point = character_->follow_point(index);
  const vecto::core::Point mapped =
      vecto::core::map_located_rig_curve_follow({point.x, point.y}, follow_located_[index], follow_);
  x = follow_space_.a * mapped.x + follow_space_.c * mapped.y + follow_space_.tx;
  y = follow_space_.b * mapped.x + follow_space_.d * mapped.y + follow_space_.ty;
}

}  // namespace vecto_runtime
