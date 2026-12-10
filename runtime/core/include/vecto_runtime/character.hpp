#pragma once

// A loaded character: a validated view over the caller's byte buffer.

#include "vecto_runtime/clip_format.hpp"  // GAME-034
#include "vecto_runtime/constraint_format.hpp"  // GAME-020
#include "vecto_runtime/corrections_format.hpp"  // GAME-013
#include "vecto_runtime/curve_follow_format.hpp"  // GAME-014
#include "vecto_runtime/controls_format.hpp"    // GAME-022
#include "vecto_runtime/draw_order_format.hpp"  // GAME-035
#include "vecto_runtime/format.hpp"
#include "vecto_runtime/mesh_format.hpp"  // GAME-010
#include "vecto_runtime/sequence_format.hpp"  // GAME-033
#include "vecto_runtime/skin_format.hpp"  // GAME-032
#include "vecto_runtime/solve_format.hpp"  // GAME-011

#include <cstdint>
#include <cstring>
#include <memory>  // GAME-011
#include <span>
#include <string>
#include <string_view>

namespace vecto_runtime {

struct LiveMeshShared;  // GAME-011: factored solve meshes (live_mesh.cpp)

enum class LoadError {
  none,
  truncated,            // the buffer ends before a structure it must hold
  bad_magic,            // not a Vecto Character file
  unsupported_version,  // another format version
  unsupported_feature,  // a required feature bit this runtime lacks
  corrupt,              // inconsistent container: directory, offsets, sizes, padding
  checksum_mismatch,    // a directory or payload CRC-32 differs
  missing_chunk,        // STRS, INFO or NODE absent
  invalid_data,         // a record breaks a validation rule
};

struct LoadStatus {
  LoadError error = LoadError::none;
  std::string message;

  bool ok() const noexcept {
    return error == LoadError::none;
  }
};

// Records of one table, read in place. `stride` may exceed sizeof(T) when a newer
// minor version appended fields; the extra bytes are ignored.
struct TableView {
  const std::uint8_t* data = nullptr;
  std::uint32_t count = 0;
  std::uint32_t stride = 0;

  template <class T>
  T get(std::uint32_t index) const noexcept {
    T record;
    std::memcpy(&record, data + static_cast<std::size_t>(index) * stride, sizeof(T));
    return record;
  }
};

// Borrows the bytes given to load(): the caller keeps them alive and unchanged for as
// long as the Character or any Instance made from it is used. Loading validates every
// rule of the specification once; accessors then trust the data and do not check
// indices (pass indices below the matching count).
class Character final {
 public:
  static LoadStatus load(std::span<const std::uint8_t> bytes, Character& out);

  std::uint16_t format_major() const noexcept {
    return major_;
  }
  std::uint16_t format_minor() const noexcept {
    return minor_;
  }
  std::uint64_t required_features() const noexcept {
    return required_features_;
  }
  std::uint64_t optional_features() const noexcept {
    return optional_features_;
  }

  std::uint32_t string_count() const noexcept {
    return strings_.count;
  }
  std::string_view string(std::uint32_t index) const noexcept;

  InfoRecord info() const noexcept {
    return info_.get<InfoRecord>(0);
  }

  std::uint32_t node_count() const noexcept {
    return nodes_.count;
  }
  NodeRecord node(std::uint32_t index) const noexcept {
    return nodes_.get<NodeRecord>(index);
  }

  std::uint32_t slot_count() const noexcept {
    return slots_.count;
  }
  SlotRecord slot(std::uint32_t index) const noexcept {
    return slots_.get<SlotRecord>(index);
  }

  std::uint32_t page_count() const noexcept {
    return pages_.count;
  }
  PageRecord page(std::uint32_t index) const noexcept {
    return pages_.get<PageRecord>(index);
  }

  std::uint32_t region_count() const noexcept {
    return regions_.count;
  }
  RegionRecord region(std::uint32_t index) const noexcept {
    return regions_.get<RegionRecord>(index);
  }

  std::uint32_t attachment_count() const noexcept {
    return attachments_.count;
  }
  AttachmentRecord attachment(std::uint32_t index) const noexcept {
    return attachments_.get<AttachmentRecord>(index);
  }

  std::uint32_t region_attachment_count() const noexcept {
    return region_attachments_.count;
  }
  RegionAttachmentRecord region_attachment(std::uint32_t index) const noexcept {
    return region_attachments_.get<RegionAttachmentRecord>(index);
  }

  std::uint32_t event_count() const noexcept {
    return events_.count;
  }
  EventRecord event(std::uint32_t index) const noexcept {
    return events_.get<EventRecord>(index);
  }

  std::uint32_t action_count() const noexcept {
    return actions_.count;
  }
  ActionRecord action(std::uint32_t index) const noexcept {
    return actions_.get<ActionRecord>(index);
  }

  std::uint32_t track_count() const noexcept {
    return tracks_.count;
  }
  TrackRecord track(std::uint32_t index) const noexcept {
    return tracks_.get<TrackRecord>(index);
  }

  std::uint32_t key_count() const noexcept {
    return keys_.count;
  }
  KeyRecord key(std::uint32_t index) const noexcept {
    return keys_.get<KeyRecord>(index);
  }

  std::uint32_t event_key_count() const noexcept {
    return event_keys_.count;
  }
  EventKeyRecord event_key(std::uint32_t index) const noexcept {
    return event_keys_.get<EventKeyRecord>(index);
  }

  // GAME-020: the constraint program, chunk CNST (constraint_format.hpp); empty without it.
  bool has_constraint_chunk() const noexcept {
    return has_constraints_;
  }
  std::uint32_t constraint_count() const noexcept {
    return constraints_.count;
  }
  ConstraintRecord constraint(std::uint32_t index) const noexcept {
    return constraints_.get<ConstraintRecord>(index);
  }
  std::uint32_t constraint_target_count() const noexcept {
    return constraint_targets_.count;
  }
  ConstraintTargetRecord constraint_target(std::uint32_t index) const noexcept {
    return constraint_targets_.get<ConstraintTargetRecord>(index);
  }
  std::uint32_t bone_rest_count() const noexcept {
    return bone_rests_.count;
  }
  // A bone's captured rest rotation (degrees); its rest rotate when the file has no CNST.
  float bone_rest(std::uint32_t node_index) const noexcept {
    return node_index < bone_rests_.count ? bone_rests_.get<float>(node_index) : node(node_index).rotate;
  }
  // GAME-010: mesh attachments (MESH) and their weights (WGHT).
  std::uint32_t mesh_count() const noexcept {
    return meshes_.count;
  }
  MeshRecord mesh(std::uint32_t index) const noexcept {
    return meshes_.get<MeshRecord>(index);
  }
  std::uint32_t mesh_vertex_count() const noexcept {
    return mesh_vertices_.count;
  }
  MeshVertexRecord mesh_vertex(std::uint32_t index) const noexcept {
    return mesh_vertices_.get<MeshVertexRecord>(index);
  }
  std::uint32_t mesh_triangle_count() const noexcept {
    return mesh_triangles_.count;
  }
  MeshTriangleRecord mesh_triangle(std::uint32_t index) const noexcept {
    return mesh_triangles_.get<MeshTriangleRecord>(index);
  }
  std::uint32_t skin_count() const noexcept {
    return skins_.count;
  }
  SkinRecord skin(std::uint32_t index) const noexcept {
    return skins_.get<SkinRecord>(index);
  }
  std::uint32_t skin_bone_count() const noexcept {
    return skin_bones_.count;
  }
  SkinBoneRecord skin_bone(std::uint32_t index) const noexcept {
    return skin_bones_.get<SkinBoneRecord>(index);
  }
  std::uint32_t vertex_weight_count() const noexcept {
    return vertex_weights_.count;
  }
  VertexWeightRecord vertex_weight(std::uint32_t index) const noexcept {
    return vertex_weights_.get<VertexWeightRecord>(index);
  }
  // Skin of a mesh, or kNone when the mesh has no weights.
  std::uint32_t mesh_skin(std::uint32_t mesh) const noexcept;

  // GAME-033: sequence attachments (SEQN).
  std::uint32_t sequence_count() const noexcept {
    return sequences_.count;
  }
  SequenceRecord sequence(std::uint32_t index) const noexcept {
    return sequences_.get<SequenceRecord>(index);
  }
  std::uint32_t sequence_frame_count() const noexcept {
    return sequence_frames_.count;
  }
  SequenceFrameRecord sequence_frame(std::uint32_t index) const noexcept {
    return sequence_frames_.get<SequenceFrameRecord>(index);
  }
  // GAME-032: skins (SKNS), the outfits that choose a frame per sequence slot, and the name
  // of every sequence frame (its drawing), or none when SKNS is absent.
  std::uint32_t skin_set_count() const noexcept {
    return skin_sets_.count;
  }
  SkinSetRecord skin_set(std::uint32_t index) const noexcept {
    return skin_sets_.get<SkinSetRecord>(index);
  }
  std::uint32_t skin_entry_count() const noexcept {
    return skin_entries_.count;
  }
  SkinEntryRecord skin_entry(std::uint32_t index) const noexcept {
    return skin_entries_.get<SkinEntryRecord>(index);
  }
  std::uint32_t frame_name_count() const noexcept {
    return frame_names_.count;
  }
  // String index of the name of sequence frame `index` (SEQN table 1 order).
  std::uint32_t frame_name(std::uint32_t index) const noexcept {
    return frame_names_.get<std::uint32_t>(index);
  }
  // GAME-034: clip and bounds shapes (CLIP) and attach points (PNTS); queries in clip_bounds.hpp.
  std::uint32_t shape_count() const noexcept {
    return shapes_.count;
  }
  ShapeRecord shape(std::uint32_t index) const noexcept {
    return shapes_.get<ShapeRecord>(index);
  }
  std::uint32_t shape_contour_count() const noexcept {
    return shape_contours_.count;
  }
  ShapeContourRecord shape_contour(std::uint32_t index) const noexcept {
    return shape_contours_.get<ShapeContourRecord>(index);
  }
  std::uint32_t shape_point_count() const noexcept {
    return shape_points_.count;
  }
  ShapePointRecord shape_point(std::uint32_t index) const noexcept {
    return shape_points_.get<ShapePointRecord>(index);
  }
  std::uint32_t clip_slot_count() const noexcept {
    return clip_slots_.count;
  }
  std::uint32_t clip_slot(std::uint32_t index) const noexcept {
    return clip_slots_.get<ClipSlotRecord>(index).slot;
  }
  std::uint32_t attach_point_count() const noexcept {
    return attach_points_.count;
  }
  AttachPointRecord attach_point(std::uint32_t index) const noexcept {
    return attach_points_.get<AttachPointRecord>(index);
  }
  // GAME-035: Draw Order entries (DORD), in the order they apply.
  std::uint32_t draw_order_count() const noexcept {
    return draw_orders_.count;
  }
  DrawOrderRecord draw_order(std::uint32_t index) const noexcept {
    return draw_orders_.get<DrawOrderRecord>(index);
  }
  // GAME-011: Live Mesh solve meshes (SOLV).
  std::uint32_t solve_binding_count() const noexcept {
    return solve_bindings_.count;
  }
  SolveBindingRecord solve_binding(std::uint32_t index) const noexcept {
    return solve_bindings_.get<SolveBindingRecord>(index);
  }
  std::uint32_t solve_bone_count() const noexcept {
    return solve_bones_.count;
  }
  SolveBoneRecord solve_bone(std::uint32_t index) const noexcept {
    return solve_bones_.get<SolveBoneRecord>(index);
  }
  std::uint32_t solve_mesh_count() const noexcept {
    return solve_meshes_.count;
  }
  SolveMeshRecord solve_mesh(std::uint32_t index) const noexcept {
    return solve_meshes_.get<SolveMeshRecord>(index);
  }
  std::uint32_t solve_vertex_count() const noexcept {
    return solve_vertices_.count;
  }
  SolveVertexRecord solve_vertex(std::uint32_t index) const noexcept {
    return solve_vertices_.get<SolveVertexRecord>(index);
  }
  std::uint32_t solve_triangle_count() const noexcept {
    return solve_triangles_.count;
  }
  SolveTriangleRecord solve_triangle(std::uint32_t index) const noexcept {
    return solve_triangles_.get<SolveTriangleRecord>(index);
  }
  std::uint32_t solve_edge_count() const noexcept {
    return solve_edges_.count;
  }
  SolveEdgeRecord solve_edge(std::uint32_t index) const noexcept {
    return solve_edges_.get<SolveEdgeRecord>(index);
  }
  std::uint32_t solve_pin_count() const noexcept {
    return solve_pins_.count;
  }
  SolvePinRecord solve_pin(std::uint32_t index) const noexcept {
    return solve_pins_.get<SolvePinRecord>(index);
  }
  std::uint32_t solved_mesh_count() const noexcept {
    return solved_meshes_.count;
  }
  SolvedMeshRecord solved_mesh(std::uint32_t index) const noexcept {
    return solved_meshes_.get<SolvedMeshRecord>(index);
  }
  std::uint32_t solve_point_count() const noexcept {
    return solve_points_.count;
  }
  SolvePointRecord solve_point(std::uint32_t index) const noexcept {
    return solve_points_.get<SolvePointRecord>(index);
  }
  // The solved-mesh record (SOLV table 7) of a mesh, or kNone when weights or nothing move it.
  std::uint32_t mesh_solved(std::uint32_t mesh) const noexcept;
  // Factors every solve mesh now (for example on a loading thread); otherwise the first pose
  // that shows one factors it. Safe while Instances of this character pose on other threads.
  void prepare_solve() const;
  // The factors shared by every Instance of this character; null without solve meshes.
  LiveMeshShared* live_mesh_shared() const noexcept {
    return live_mesh_.get();
  }

  // GAME-013: pose-driven corrections (CORR, corrections.cpp).
  std::uint32_t corrected_mesh_count() const noexcept {
    return corrected_meshes_.count;
  }
  CorrectedMeshRecord corrected_mesh(std::uint32_t index) const noexcept {
    return corrected_meshes_.get<CorrectedMeshRecord>(index);
  }
  std::uint32_t correction_set_count() const noexcept {
    return correction_sets_.count;
  }
  CorrectionSetRecord correction_set(std::uint32_t index) const noexcept {
    return correction_sets_.get<CorrectionSetRecord>(index);
  }
  std::uint32_t correction_driver_count() const noexcept {
    return correction_drivers_.count;
  }
  CorrectionDriverRecord correction_driver(std::uint32_t index) const noexcept {
    return correction_drivers_.get<CorrectionDriverRecord>(index);
  }
  std::uint32_t correction_sample_count() const noexcept {
    return correction_samples_.count;
  }
  float correction_sample(std::uint32_t index) const noexcept {
    return correction_samples_.get<float>(index);
  }
  std::uint32_t correction_shape_count() const noexcept {
    return correction_shapes_.count;
  }
  CorrectionShapeRecord correction_shape(std::uint32_t index) const noexcept {
    return correction_shapes_.get<CorrectionShapeRecord>(index);
  }
  std::uint32_t correction_delta_count() const noexcept {
    return correction_deltas_.count;
  }
  CorrectionDeltaRecord correction_delta(std::uint32_t index) const noexcept {
    return correction_deltas_.get<CorrectionDeltaRecord>(index);
  }
  // The corrected-mesh record (CORR table 0) of a mesh, or kNone.
  std::uint32_t mesh_corrections(std::uint32_t mesh) const noexcept;

  // GAME-014: Curve Follow bindings (CFOL, curve_follow.cpp).
  std::uint32_t follow_binding_count() const noexcept {
    return follow_bindings_.count;
  }
  FollowBindingRecord follow_binding(std::uint32_t index) const noexcept {
    return follow_bindings_.get<FollowBindingRecord>(index);
  }
  std::uint32_t follow_bone_count() const noexcept {
    return follow_bones_.count;
  }
  FollowBoneRecord follow_bone(std::uint32_t index) const noexcept {
    return follow_bones_.get<FollowBoneRecord>(index);
  }
  std::uint32_t followed_mesh_count() const noexcept {
    return followed_meshes_.count;
  }
  FollowedMeshRecord followed_mesh(std::uint32_t index) const noexcept {
    return followed_meshes_.get<FollowedMeshRecord>(index);
  }
  std::uint32_t follow_point_count() const noexcept {
    return follow_points_.count;
  }
  FollowPointRecord follow_point(std::uint32_t index) const noexcept {
    return follow_points_.get<FollowPointRecord>(index);
  }
  // The followed-mesh record (CFOL table 2) of a mesh, or kNone.
  std::uint32_t mesh_followed(std::uint32_t mesh) const noexcept;
  // GAME-022: controls, pose sets and path attachments, chunk CTRL (controls_format.hpp).
  std::uint32_t control_count() const noexcept {
    return controls_.count;
  }
  ControlRecord control(std::uint32_t index) const noexcept {
    return controls_.get<ControlRecord>(index);
  }
  std::uint32_t pose_set_count() const noexcept {
    return pose_sets_.count;
  }
  PoseSetRecord pose_set(std::uint32_t index) const noexcept {
    return pose_sets_.get<PoseSetRecord>(index);
  }
  std::uint32_t pose_count() const noexcept {
    return poses_.count;
  }
  PoseRecord pose(std::uint32_t index) const noexcept {
    return poses_.get<PoseRecord>(index);
  }
  std::uint32_t pose_target_count() const noexcept {
    return pose_targets_.count;
  }
  PoseTargetRecord pose_target(std::uint32_t index) const noexcept {
    return pose_targets_.get<PoseTargetRecord>(index);
  }
  std::uint32_t pose_value_count() const noexcept {
    return pose_values_.count;
  }
  PoseValueRecord pose_value(std::uint32_t index) const noexcept {
    return pose_values_.get<PoseValueRecord>(index);
  }
  std::uint32_t path_count() const noexcept {
    return paths_.count;
  }
  PathRecord path(std::uint32_t index) const noexcept {
    return paths_.get<PathRecord>(index);
  }
  std::uint32_t path_point_count() const noexcept {
    return path_points_.count;
  }
  PathPointRecord path_point(std::uint32_t index) const noexcept {
    return path_points_.get<PathPointRecord>(index);
  }
  std::uint32_t path_follow_count() const noexcept {
    return path_follows_.count;
  }
  PathFollowRecord path_follow(std::uint32_t index) const noexcept {
    return path_follows_.get<PathFollowRecord>(index);
  }

  // Index of the element with this name, or kNone.
  std::uint32_t find_node(std::string_view name) const noexcept;
  std::uint32_t find_slot(std::string_view name) const noexcept;
  std::uint32_t find_action(std::string_view name) const noexcept;

 private:
  std::span<const std::uint8_t> bytes_;
  std::uint16_t major_ = 0;
  std::uint16_t minor_ = 0;
  std::uint64_t required_features_ = 0;
  std::uint64_t optional_features_ = 0;

  TableView strings_;
  TableView string_bytes_;
  TableView info_;
  TableView nodes_;
  TableView slots_;
  TableView pages_;
  TableView regions_;
  TableView attachments_;
  TableView region_attachments_;
  TableView events_;
  TableView actions_;
  TableView tracks_;
  TableView keys_;
  TableView event_keys_;
  // GAME-020: chunk CNST.
  bool has_constraints_ = false;
  TableView constraints_;
  TableView constraint_targets_;
  TableView bone_rests_;
  // GAME-010.
  TableView meshes_;
  TableView mesh_vertices_;
  TableView mesh_triangles_;
  TableView skins_;
  TableView skin_bones_;
  TableView vertex_weights_;
  // GAME-033.
  TableView sequences_;
  TableView sequence_frames_;
  // GAME-032.
  TableView skin_sets_;
  TableView skin_entries_;
  TableView frame_names_;
  TableView draw_orders_;  // GAME-035
  // GAME-011.
  TableView solve_bindings_;
  TableView solve_bones_;
  TableView solve_meshes_;
  TableView solve_vertices_;
  TableView solve_triangles_;
  TableView solve_edges_;
  TableView solve_pins_;
  TableView solved_meshes_;
  TableView solve_points_;
  std::shared_ptr<LiveMeshShared> live_mesh_;
  // GAME-013.
  TableView corrected_meshes_;
  TableView correction_sets_;
  TableView correction_drivers_;
  TableView correction_samples_;
  TableView correction_shapes_;
  TableView correction_deltas_;
  // GAME-014.
  TableView follow_bindings_;
  TableView follow_bones_;
  TableView followed_meshes_;
  TableView follow_points_;
  // GAME-022: chunk CTRL.
  TableView controls_;
  TableView pose_sets_;
  TableView poses_;
  TableView pose_targets_;
  TableView pose_values_;
  TableView paths_;
  TableView path_points_;
  TableView path_follows_;
  // GAME-034: chunks CLIP and PNTS.
  TableView shapes_;
  TableView shape_contours_;
  TableView shape_points_;
  TableView clip_slots_;
  TableView attach_points_;
};

}  // namespace vecto_runtime
