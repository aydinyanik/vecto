#pragma once

// Editable in-memory form of a character for tools and exporters: the binary records
// plus an owned string list. The JSON reader and writer, and the binary writer, work
// on this form; the runtime core never sees it.

#include "vecto_runtime/character.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime::tools {

struct CharacterData {
  std::vector<std::string> strings;

  InfoRecord info{};
  std::vector<NodeRecord> nodes;
  std::vector<SlotRecord> slots;
  std::vector<PageRecord> pages;
  std::vector<RegionRecord> regions;
  std::vector<AttachmentRecord> attachments;
  std::vector<RegionAttachmentRecord> region_attachments;
  std::vector<EventRecord> events;
  std::vector<ActionRecord> actions;
  std::vector<TrackRecord> tracks;
  std::vector<KeyRecord> keys;
  std::vector<EventKeyRecord> event_keys;
  // GAME-020: the constraint program (CNST); bone_rests holds one value per node when present.
  std::vector<ConstraintRecord> constraints;
  std::vector<ConstraintTargetRecord> constraint_targets;
  std::vector<float> bone_rests;
  // GAME-010: mesh attachments (MESH) and their weights (WGHT).
  std::vector<MeshRecord> meshes;
  std::vector<MeshVertexRecord> mesh_vertices;
  std::vector<MeshTriangleRecord> mesh_triangles;
  std::vector<SkinRecord> skins;
  std::vector<SkinBoneRecord> skin_bones;
  std::vector<VertexWeightRecord> vertex_weights;
  // GAME-011: Live Mesh solve meshes (SOLV), its nine tables in order.
  std::vector<SolveBindingRecord> solve_bindings;
  std::vector<SolveBoneRecord> solve_bones;
  std::vector<SolveMeshRecord> solve_meshes;
  std::vector<SolveVertexRecord> solve_vertices;
  std::vector<SolveTriangleRecord> solve_triangles;
  std::vector<SolveEdgeRecord> solve_edges;
  std::vector<SolvePinRecord> solve_pins;
  std::vector<SolvedMeshRecord> solved_meshes;
  std::vector<SolvePointRecord> solve_points;
  // GAME-033: sequence attachments (SEQN).
  std::vector<SequenceRecord> sequences;
  std::vector<SequenceFrameRecord> sequence_frames;
  // GAME-032: skins (SKNS) and the name (string index) of every sequence frame, or none.
  std::vector<SkinSetRecord> skin_sets;
  std::vector<SkinEntryRecord> skin_entries;
  std::vector<std::uint32_t> frame_names;
  // GAME-013: pose-driven corrections (CORR), its six tables in order.
  std::vector<CorrectedMeshRecord> corrected_meshes;
  std::vector<CorrectionSetRecord> correction_sets;
  std::vector<CorrectionDriverRecord> correction_drivers;
  std::vector<float> correction_samples;
  std::vector<CorrectionShapeRecord> correction_shapes;
  std::vector<CorrectionDeltaRecord> correction_deltas;
  // GAME-014: Curve Follow bindings (CFOL), its four tables in order.
  std::vector<FollowBindingRecord> follow_bindings;
  std::vector<FollowBoneRecord> follow_bones;
  std::vector<FollowedMeshRecord> followed_meshes;
  std::vector<FollowPointRecord> follow_points;
  // GAME-022: controls, pose sets and path attachments (CTRL).
  std::vector<ControlRecord> controls;
  std::vector<PoseSetRecord> pose_sets;
  std::vector<PoseRecord> poses;
  std::vector<PoseTargetRecord> pose_targets;
  std::vector<PoseValueRecord> pose_values;
  std::vector<PathRecord> paths;
  std::vector<PathPointRecord> path_points;
  std::vector<PathFollowRecord> path_follows;
  // GAME-034: clip and bounds shapes (CLIP) and attach points (PNTS).
  std::vector<ShapeRecord> shapes;
  std::vector<ShapeContourRecord> shape_contours;
  std::vector<ShapePointRecord> shape_points;
  std::vector<ClipSlotRecord> clip_slots;
  std::vector<AttachPointRecord> attach_points;
  // GAME-035: Draw Order entries (DORD), in the order they apply.
  std::vector<DrawOrderRecord> draw_orders;

  // Index of `text` in `strings`, appending it when new.
  std::uint32_t intern(std::string_view text);
  std::string_view text(std::uint32_t index) const;
};

// Feature bits the content uses: the required set and the optional set the binary
// writer stores.
std::uint64_t required_features_of(const CharacterData& data);
std::uint64_t optional_features_of(const CharacterData& data);

// Binary encoding in canonical form: chunks in the order STRS INFO NODE SLOT REGN ATCH
// EVNT ACTN, strings deduplicated in first-use order. Does not validate; load the
// result with Character::load to validate it.
std::vector<std::uint8_t> encode_binary(const CharacterData& data);

// Copies a loaded (validated) character into the editable form.
CharacterData decode_character(const Character& character);

// JSON form (runtime/spec/format.md, section "JSON form"). read_json checks syntax,
// fields and references; record rules are checked by encoding and loading.
bool read_json(std::string_view text, CharacterData& out, std::string& error);
std::string write_json(const CharacterData& data);

// Reads a file as JSON or binary (by its first byte), validates it fully and returns
// both the bytes and the loaded character. `bytes` must outlive `character`.
bool load_any(const std::string& path, std::vector<std::uint8_t>& bytes, Character& character,
              std::string& error);

}  // namespace vecto_runtime::tools
