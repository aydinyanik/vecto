// Binary writer, decoding into the editable form, and file loading for tools.

#include "vecto_runtime_tools/character_data.hpp"
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021

#include <algorithm>  // GAME-033
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <unordered_map>

namespace vecto_runtime::tools {

namespace {

struct RawTable {
  const void* data;
  std::uint32_t count;
  std::uint32_t stride;
};

template <class T>
RawTable table_of(const std::vector<T>& records) {
  return RawTable{records.data(), static_cast<std::uint32_t>(records.size()), sizeof(T)};
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
  std::memcpy(bytes.data() + at, &value, sizeof(value));
}

std::size_t align_up(std::size_t value) {
  return (value + (kAlignment - 1)) & ~static_cast<std::size_t>(kAlignment - 1);
}

// Chunk payload: table count, reserved, descriptors, then each table at the next
// multiple of 8 with zero padding. The payload ends where the last table ends.
std::vector<std::uint8_t> build_chunk(std::initializer_list<RawTable> tables) {
  const auto count = static_cast<std::uint32_t>(tables.size());
  std::vector<std::uint8_t> bytes(kChunkHeaderSize + static_cast<std::size_t>(count) * kTableDescriptorSize, 0);
  put_u32(bytes, 0, count);
  std::size_t descriptor = kChunkHeaderSize;
  for (const RawTable& table : tables) {
    const std::size_t offset = align_up(bytes.size());
    const std::size_t size = static_cast<std::size_t>(table.count) * table.stride;
    bytes.resize(offset + size, 0);
    if (size > 0) {
      std::memcpy(bytes.data() + offset, table.data, size);
    }
    put_u32(bytes, descriptor, static_cast<std::uint32_t>(offset));
    put_u32(bytes, descriptor + 4, table.count);
    put_u32(bytes, descriptor + 8, table.stride);
    descriptor += kTableDescriptorSize;
  }
  return bytes;
}

// Rebuilds the string list in first-use order over the records, so equal content
// always encodes to equal bytes.
class StringRemap final {
 public:
  explicit StringRemap(const CharacterData& source) : source_(source) {}

  void apply(std::uint32_t& index) {
    if (index >= source_.strings.size()) {
      return;  // kNone or invalid: left for validation to report
    }
    const std::string& text = source_.strings[index];
    const auto found = lookup_.find(text);
    if (found != lookup_.end()) {
      index = found->second;
      return;
    }
    const auto next = static_cast<std::uint32_t>(strings.size());
    strings.push_back(text);
    lookup_.emplace(text, next);
    index = next;
  }

  std::vector<std::string> strings;

 private:
  const CharacterData& source_;
  std::unordered_map<std::string, std::uint32_t> lookup_;
};

CharacterData canonical(const CharacterData& data) {
  CharacterData out = data;
  StringRemap remap(data);
  remap.apply(out.info.name);
  remap.apply(out.info.exporter);
  remap.apply(out.info.exporter_version);
  remap.apply(out.info.source_hash);
  for (auto& node : out.nodes) {
    remap.apply(node.id);
    remap.apply(node.name);
  }
  for (auto& slot : out.slots) {
    remap.apply(slot.id);
    remap.apply(slot.name);
  }
  for (auto& page : out.pages) {
    remap.apply(page.path);
  }
  for (auto& region : out.regions) {
    remap.apply(region.id);
    remap.apply(region.name);
  }
  for (auto& attachment : out.attachments) {
    remap.apply(attachment.id);
    remap.apply(attachment.name);
  }
  for (auto& event : out.events) {
    remap.apply(event.id);
    remap.apply(event.name);
    remap.apply(event.text);
  }
  for (auto& action : out.actions) {
    remap.apply(action.id);
    remap.apply(action.name);
  }
  for (auto& key : out.event_keys) {
    remap.apply(key.text);
  }
  // GAME-020: CNST follows ACTN (MESH and WGHT hold no strings).
  for (auto& constraint : out.constraints) {
    remap.apply(constraint.id);
    remap.apply(constraint.name);
  }
  // GAME-022: CTRL follows CNST.
  for (auto& control : out.controls) {
    remap.apply(control.id);
    remap.apply(control.name);
  }
  for (auto& set : out.pose_sets) {
    remap.apply(set.id);
    remap.apply(set.name);
  }
  for (auto& pose : out.poses) {
    remap.apply(pose.id);
    remap.apply(pose.name);
  }
  // GAME-034: CLIP and PNTS follow CTRL.
  for (auto& shape : out.shapes) {
    remap.apply(shape.id);
    remap.apply(shape.name);
  }
  for (auto& point : out.attach_points) {
    remap.apply(point.id);
    remap.apply(point.name);
  }
  // GAME-032: SKNS comes last.
  for (auto& skin : out.skin_sets) {
    remap.apply(skin.id);
    remap.apply(skin.name);
  }
  for (auto& name : out.frame_names) {
    remap.apply(name);
  }
  out.strings = std::move(remap.strings);
  return out;
}

std::string_view load_error_name(LoadError error) {
  switch (error) {
    case LoadError::none:
      return "ok";
    case LoadError::truncated:
      return "truncated";
    case LoadError::bad_magic:
      return "bad magic";
    case LoadError::unsupported_version:
      return "unsupported version";
    case LoadError::unsupported_feature:
      return "unsupported feature";
    case LoadError::corrupt:
      return "corrupt";
    case LoadError::checksum_mismatch:
      return "checksum mismatch";
    case LoadError::missing_chunk:
      return "missing chunk";
    case LoadError::invalid_data:
      return "invalid data";
  }
  return "error";
}

}  // namespace

std::uint32_t CharacterData::intern(std::string_view value) {
  for (std::size_t index = 0; index < strings.size(); ++index) {
    if (strings[index] == value) {
      return static_cast<std::uint32_t>(index);
    }
  }
  strings.emplace_back(value);
  return static_cast<std::uint32_t>(strings.size() - 1);
}

std::string_view CharacterData::text(std::uint32_t index) const {
  return index < strings.size() ? std::string_view(strings[index]) : std::string_view();
}

std::uint64_t required_features_of(const CharacterData& data) {
  std::uint64_t features = 0;
  if (!data.region_attachments.empty()) {
    features |= feature::region_attachments;
  }
  for (const auto& key : data.keys) {
    if (key.interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
      features |= feature::bezier_keys;
    }
  }
  for (const auto& track : data.tracks) {
    if (track.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      features |= feature::slot_tracks;
    }
  }
  if (!data.constraints.empty()) {
    features |= feature::constraints;  // GAME-020
  }
  // GAME-021: Spring, Delay and Spring Chain.
  for (const auto& record : data.constraints) {
    if (is_stateful_constraint(record.kind)) {
      features |= feature::stateful_constraints;
    }
  }
  // GAME-010.
  if (!data.meshes.empty()) {
    features |= feature::mesh_attachments;
  }
  if (!data.skins.empty()) {
    features |= feature::weights;
  }
  // GAME-011.
  if (!data.solve_bindings.empty()) {
    features |= feature::solve_mesh;
  }
  // GAME-033: sequence attachments or sequence_frame tracks.
  const bool frame_tracks = std::any_of(data.tracks.begin(), data.tracks.end(), [](const TrackRecord& track) {
    return track.channel == static_cast<std::uint32_t>(Channel::sequence_frame);
  });
  if (!data.sequences.empty() || frame_tracks) {
    features |= feature::sequences;
  }
  // GAME-013.
  if (!data.corrected_meshes.empty()) {
    features |= feature::corrections;
  }
  // GAME-022: CTRL, or a Path Follow entry.
  const bool follows = std::any_of(data.constraints.begin(), data.constraints.end(), [](const ConstraintRecord& entry) {
    return entry.kind == kConstraintKindPathFollow;
  });
  if (!data.controls.empty() || !data.pose_sets.empty() || !data.paths.empty() || follows) {
    features |= feature::controls;
  }
  // GAME-014.
  if (!data.follow_bindings.empty() || !data.followed_meshes.empty()) {
    features |= feature::curve_follow;
  }
  // GAME-032.
  if (!data.skin_sets.empty()) {
    features |= feature::skins;
  }
  // GAME-034: a clip changes what is drawn; bounds alone do not (optional_features_of).
  if (std::any_of(data.shapes.begin(), data.shapes.end(), [](const ShapeRecord& shape) {
        return shape.kind == static_cast<std::uint32_t>(ShapeKind::clip);
      })) {
    features |= feature::clips_and_bounds;
  }
  // GAME-035: Draw Order entries or draw_order tracks.
  const bool order_tracks = std::any_of(data.tracks.begin(), data.tracks.end(), [](const TrackRecord& track) {
    return track.channel == static_cast<std::uint32_t>(Channel::draw_order);
  });
  if (!data.draw_orders.empty() || order_tracks) {
    features |= feature::draw_order;
  }
  return features;
}

std::uint64_t optional_features_of(const CharacterData& data) {
  std::uint64_t features = data.events.empty() ? 0 : feature::events;
  // GAME-044: pages of more than one scale are atlas Sizes (spec section 21).
  const bool sizes = std::any_of(data.pages.begin(), data.pages.end(), [&](const PageRecord& page) {
    return page.scale != data.pages.front().scale;
  });
  if (sizes) {
    features |= feature::atlas_variants;
  }
  // GAME-034: bounds without a clip, and attach points, are optional.
  if (!data.shapes.empty() && (required_features_of(data) & feature::clips_and_bounds) == 0) {
    features |= feature::clips_and_bounds;
  }
  if (!data.attach_points.empty()) {
    features |= feature::attach_points;
  }
  return features;
}

std::vector<std::uint8_t> encode_binary(const CharacterData& source) {
  const CharacterData data = canonical(source);

  std::vector<StringEntry> entries;
  std::vector<std::uint8_t> text;
  for (const std::string& value : data.strings) {
    entries.push_back(StringEntry{static_cast<std::uint32_t>(text.size()),
                                  static_cast<std::uint32_t>(value.size())});
    text.insert(text.end(), value.begin(), value.end());
    text.push_back(0);
  }
  const std::vector<InfoRecord> info{data.info};

  struct Chunk {
    std::uint32_t tag;
    std::vector<std::uint8_t> payload;
  };
  std::vector<Chunk> chunks = {
      {tag::strs, build_chunk({table_of(entries), table_of(text)})},
      {tag::info, build_chunk({table_of(info)})},
      {tag::node, build_chunk({table_of(data.nodes)})},
      {tag::slot, build_chunk({table_of(data.slots)})},
      {tag::regn, build_chunk({table_of(data.pages), table_of(data.regions)})},
      {tag::atch, build_chunk({table_of(data.attachments), table_of(data.region_attachments)})},
      {tag::evnt, build_chunk({table_of(data.events)})},
      {tag::actn, build_chunk({table_of(data.actions), table_of(data.tracks), table_of(data.keys),
                               table_of(data.event_keys)})},
      // GAME-010: mesh attachments and their weights.
      {tag::mesh, build_chunk({table_of(data.meshes), table_of(data.mesh_vertices), table_of(data.mesh_triangles)})},
      {tag::wght, build_chunk({table_of(data.skins), table_of(data.skin_bones), table_of(data.vertex_weights)})},
  };
  // GAME-020: CNST only when the program has entries, so other files keep their bytes.
  if (!data.constraints.empty()) {
    chunks.push_back({tag::cnst, build_chunk({table_of(data.constraints), table_of(data.constraint_targets),
                                              table_of(data.bone_rests)})});
  }
  // GAME-011: SOLV last, only with a Live Mesh binding, so other files keep their bytes.
  if (!data.solve_bindings.empty()) {
    chunks.push_back({tag::solv, build_chunk({table_of(data.solve_bindings), table_of(data.solve_bones),
                                              table_of(data.solve_meshes), table_of(data.solve_vertices),
                                              table_of(data.solve_triangles), table_of(data.solve_edges),
                                              table_of(data.solve_pins), table_of(data.solved_meshes),
                                              table_of(data.solve_points)})});
  }
  // GAME-033: SEQN after them, only with a sequence attachment, so other files keep their bytes.
  if (!data.sequences.empty()) {
    chunks.push_back({tag::seqn, build_chunk({table_of(data.sequences), table_of(data.sequence_frames)})});
  }
  // GAME-013: CORR last, only with a corrected mesh, so other files keep their bytes.
  if (!data.corrected_meshes.empty()) {
    chunks.push_back({tag::corr, build_chunk({table_of(data.corrected_meshes), table_of(data.correction_sets),
                                              table_of(data.correction_drivers), table_of(data.correction_samples),
                                              table_of(data.correction_shapes), table_of(data.correction_deltas)})});
  }
  // GAME-022: CTRL only when it holds controls, pose sets or paths.
  if (!data.controls.empty() || !data.pose_sets.empty() || !data.paths.empty()) {
    chunks.push_back({tag::ctrl, build_chunk({table_of(data.controls), table_of(data.pose_sets), table_of(data.poses),
                                              table_of(data.pose_targets), table_of(data.pose_values),
                                              table_of(data.paths), table_of(data.path_points),
                                              table_of(data.path_follows)})});
  }
  // GAME-014: CFOL after them, only with a Curve Follow binding, so other files keep their bytes.
  if (!data.follow_bindings.empty() || !data.followed_meshes.empty()) {
    chunks.push_back({tag::cfol, build_chunk({table_of(data.follow_bindings), table_of(data.follow_bones),
                                              table_of(data.followed_meshes), table_of(data.follow_points)})});
  }
  // GAME-034: CLIP and PNTS last, each only when it holds a record, so other files keep their bytes.
  if (!data.shapes.empty()) {
    chunks.push_back({tag::clip, build_chunk({table_of(data.shapes), table_of(data.shape_contours),
                                              table_of(data.shape_points), table_of(data.clip_slots)})});
  }
  if (!data.attach_points.empty()) {
    chunks.push_back({tag::pnts, build_chunk({table_of(data.attach_points)})});
  }
  // GAME-032: SKNS after them (before DORD), only with a skin, so other files keep their bytes.
  if (!data.skin_sets.empty()) {
    chunks.push_back({tag::skns, build_chunk({table_of(data.skin_sets), table_of(data.skin_entries),
                                              table_of(data.frame_names)})});
  }
  // GAME-035: DORD last, only when it holds an entry, so other files keep their bytes.
  if (!data.draw_orders.empty()) {
    chunks.push_back({tag::dord, build_chunk({table_of(data.draw_orders)})});
  }
  const auto chunk_count = static_cast<std::uint32_t>(chunks.size());

  std::vector<std::uint8_t> bytes(kHeaderSize + chunk_count * kDirectoryEntrySize, 0);
  std::size_t entry = kHeaderSize;
  for (const Chunk& chunk : chunks) {
    const std::size_t offset = align_up(bytes.size());
    bytes.resize(offset + chunk.payload.size(), 0);
    if (!chunk.payload.empty()) {
      std::memcpy(bytes.data() + offset, chunk.payload.data(), chunk.payload.size());
    }
    put_u32(bytes, entry, chunk.tag);
    put_u32(bytes, entry + 8, static_cast<std::uint32_t>(offset));
    put_u32(bytes, entry + 12, static_cast<std::uint32_t>(chunk.payload.size()));
    put_u32(bytes, entry + 16, crc32(chunk.payload.data(), chunk.payload.size()));
    entry += kDirectoryEntrySize;
  }
  bytes.resize(align_up(bytes.size()), 0);

  const std::uint64_t required = required_features_of(data);
  const std::uint64_t optional = optional_features_of(data);
  put_u32(bytes, 0, kMagic);
  const std::uint16_t version[2] = {kFormatMajor, kFormatMinor};
  std::memcpy(bytes.data() + 4, version, sizeof(version));
  std::memcpy(bytes.data() + 8, &required, sizeof(required));
  std::memcpy(bytes.data() + 16, &optional, sizeof(optional));
  put_u32(bytes, 24, chunk_count);
  put_u32(bytes, 28, static_cast<std::uint32_t>(bytes.size()));
  put_u32(bytes, 32, crc32(bytes.data() + kHeaderSize, chunk_count * kDirectoryEntrySize));
  return bytes;
}

CharacterData decode_character(const Character& character) {
  CharacterData data;
  for (std::uint32_t index = 0; index < character.string_count(); ++index) {
    data.strings.emplace_back(character.string(index));
  }
  data.info = character.info();
  for (std::uint32_t index = 0; index < character.node_count(); ++index) {
    data.nodes.push_back(character.node(index));
  }
  for (std::uint32_t index = 0; index < character.slot_count(); ++index) {
    data.slots.push_back(character.slot(index));
  }
  for (std::uint32_t index = 0; index < character.page_count(); ++index) {
    data.pages.push_back(character.page(index));
  }
  for (std::uint32_t index = 0; index < character.region_count(); ++index) {
    data.regions.push_back(character.region(index));
  }
  for (std::uint32_t index = 0; index < character.attachment_count(); ++index) {
    data.attachments.push_back(character.attachment(index));
  }
  for (std::uint32_t index = 0; index < character.region_attachment_count(); ++index) {
    data.region_attachments.push_back(character.region_attachment(index));
  }
  for (std::uint32_t index = 0; index < character.event_count(); ++index) {
    data.events.push_back(character.event(index));
  }
  for (std::uint32_t index = 0; index < character.action_count(); ++index) {
    data.actions.push_back(character.action(index));
  }
  for (std::uint32_t index = 0; index < character.track_count(); ++index) {
    data.tracks.push_back(character.track(index));
  }
  for (std::uint32_t index = 0; index < character.key_count(); ++index) {
    data.keys.push_back(character.key(index));
  }
  for (std::uint32_t index = 0; index < character.event_key_count(); ++index) {
    data.event_keys.push_back(character.event_key(index));
  }
  // GAME-020
  for (std::uint32_t index = 0; index < character.constraint_count(); ++index) {
    data.constraints.push_back(character.constraint(index));
  }
  for (std::uint32_t index = 0; index < character.constraint_target_count(); ++index) {
    data.constraint_targets.push_back(character.constraint_target(index));
  }
  for (std::uint32_t index = 0; index < character.bone_rest_count(); ++index) {
    data.bone_rests.push_back(character.bone_rest(index));
  }
  // GAME-010.
  for (std::uint32_t index = 0; index < character.mesh_count(); ++index) {
    data.meshes.push_back(character.mesh(index));
  }
  for (std::uint32_t index = 0; index < character.mesh_vertex_count(); ++index) {
    data.mesh_vertices.push_back(character.mesh_vertex(index));
  }
  for (std::uint32_t index = 0; index < character.mesh_triangle_count(); ++index) {
    data.mesh_triangles.push_back(character.mesh_triangle(index));
  }
  for (std::uint32_t index = 0; index < character.skin_count(); ++index) {
    data.skins.push_back(character.skin(index));
  }
  for (std::uint32_t index = 0; index < character.skin_bone_count(); ++index) {
    data.skin_bones.push_back(character.skin_bone(index));
  }
  for (std::uint32_t index = 0; index < character.vertex_weight_count(); ++index) {
    data.vertex_weights.push_back(character.vertex_weight(index));
  }
  // GAME-011.
  for (std::uint32_t index = 0; index < character.solve_binding_count(); ++index) {
    data.solve_bindings.push_back(character.solve_binding(index));
  }
  for (std::uint32_t index = 0; index < character.solve_bone_count(); ++index) {
    data.solve_bones.push_back(character.solve_bone(index));
  }
  for (std::uint32_t index = 0; index < character.solve_mesh_count(); ++index) {
    data.solve_meshes.push_back(character.solve_mesh(index));
  }
  for (std::uint32_t index = 0; index < character.solve_vertex_count(); ++index) {
    data.solve_vertices.push_back(character.solve_vertex(index));
  }
  for (std::uint32_t index = 0; index < character.solve_triangle_count(); ++index) {
    data.solve_triangles.push_back(character.solve_triangle(index));
  }
  for (std::uint32_t index = 0; index < character.solve_edge_count(); ++index) {
    data.solve_edges.push_back(character.solve_edge(index));
  }
  for (std::uint32_t index = 0; index < character.solve_pin_count(); ++index) {
    data.solve_pins.push_back(character.solve_pin(index));
  }
  for (std::uint32_t index = 0; index < character.solved_mesh_count(); ++index) {
    data.solved_meshes.push_back(character.solved_mesh(index));
  }
  for (std::uint32_t index = 0; index < character.solve_point_count(); ++index) {
    data.solve_points.push_back(character.solve_point(index));
  }
  // GAME-033.
  for (std::uint32_t index = 0; index < character.sequence_count(); ++index) {
    data.sequences.push_back(character.sequence(index));
  }
  for (std::uint32_t index = 0; index < character.sequence_frame_count(); ++index) {
    data.sequence_frames.push_back(character.sequence_frame(index));
  }
  // GAME-013.
  for (std::uint32_t index = 0; index < character.corrected_mesh_count(); ++index) {
    data.corrected_meshes.push_back(character.corrected_mesh(index));
  }
  for (std::uint32_t index = 0; index < character.correction_set_count(); ++index) {
    data.correction_sets.push_back(character.correction_set(index));
  }
  for (std::uint32_t index = 0; index < character.correction_driver_count(); ++index) {
    data.correction_drivers.push_back(character.correction_driver(index));
  }
  for (std::uint32_t index = 0; index < character.correction_sample_count(); ++index) {
    data.correction_samples.push_back(character.correction_sample(index));
  }
  for (std::uint32_t index = 0; index < character.correction_shape_count(); ++index) {
    data.correction_shapes.push_back(character.correction_shape(index));
  }
  for (std::uint32_t index = 0; index < character.correction_delta_count(); ++index) {
    data.correction_deltas.push_back(character.correction_delta(index));
  }
  // GAME-022.
  for (std::uint32_t index = 0; index < character.control_count(); ++index) {
    data.controls.push_back(character.control(index));
  }
  for (std::uint32_t index = 0; index < character.pose_set_count(); ++index) {
    data.pose_sets.push_back(character.pose_set(index));
  }
  for (std::uint32_t index = 0; index < character.pose_count(); ++index) {
    data.poses.push_back(character.pose(index));
  }
  for (std::uint32_t index = 0; index < character.pose_target_count(); ++index) {
    data.pose_targets.push_back(character.pose_target(index));
  }
  for (std::uint32_t index = 0; index < character.pose_value_count(); ++index) {
    data.pose_values.push_back(character.pose_value(index));
  }
  for (std::uint32_t index = 0; index < character.path_count(); ++index) {
    data.paths.push_back(character.path(index));
  }
  for (std::uint32_t index = 0; index < character.path_point_count(); ++index) {
    data.path_points.push_back(character.path_point(index));
  }
  for (std::uint32_t index = 0; index < character.path_follow_count(); ++index) {
    data.path_follows.push_back(character.path_follow(index));
  }
  // GAME-014.
  for (std::uint32_t index = 0; index < character.follow_binding_count(); ++index) {
    data.follow_bindings.push_back(character.follow_binding(index));
  }
  for (std::uint32_t index = 0; index < character.follow_bone_count(); ++index) {
    data.follow_bones.push_back(character.follow_bone(index));
  }
  for (std::uint32_t index = 0; index < character.followed_mesh_count(); ++index) {
    data.followed_meshes.push_back(character.followed_mesh(index));
  }
  for (std::uint32_t index = 0; index < character.follow_point_count(); ++index) {
    data.follow_points.push_back(character.follow_point(index));
  }
  // GAME-032.
  for (std::uint32_t index = 0; index < character.skin_set_count(); ++index) {
    data.skin_sets.push_back(character.skin_set(index));
  }
  for (std::uint32_t index = 0; index < character.skin_entry_count(); ++index) {
    data.skin_entries.push_back(character.skin_entry(index));
  }
  for (std::uint32_t index = 0; index < character.frame_name_count(); ++index) {
    data.frame_names.push_back(character.frame_name(index));
  }
  // GAME-034.
  for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
    data.shapes.push_back(character.shape(index));
  }
  for (std::uint32_t index = 0; index < character.shape_contour_count(); ++index) {
    data.shape_contours.push_back(character.shape_contour(index));
  }
  for (std::uint32_t index = 0; index < character.shape_point_count(); ++index) {
    data.shape_points.push_back(character.shape_point(index));
  }
  for (std::uint32_t index = 0; index < character.clip_slot_count(); ++index) {
    data.clip_slots.push_back(ClipSlotRecord{character.clip_slot(index)});
  }
  for (std::uint32_t index = 0; index < character.attach_point_count(); ++index) {
    data.attach_points.push_back(character.attach_point(index));
  }
  // GAME-035.
  for (std::uint32_t index = 0; index < character.draw_order_count(); ++index) {
    data.draw_orders.push_back(character.draw_order(index));
  }
  return data;
}

bool load_any(const std::string& path, std::vector<std::uint8_t>& bytes, Character& character,
              std::string& error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = "cannot open " + path;
    return false;
  }
  bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  std::size_t first = 0;
  while (first < bytes.size() &&
         (bytes[first] == ' ' || bytes[first] == '\t' || bytes[first] == '\r' || bytes[first] == '\n')) {
    ++first;
  }
  if (first < bytes.size() && bytes[first] == '{') {
    CharacterData data;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!read_json(text, data, error)) {
      error = path + ": " + error;
      return false;
    }
    bytes = encode_binary(data);
  }
  const LoadStatus status = Character::load(bytes, character);
  if (!status.ok()) {
    error = path + ": " + std::string(load_error_name(status.error)) + ": " + status.message;
    return false;
  }
  return true;
}

}  // namespace vecto_runtime::tools
