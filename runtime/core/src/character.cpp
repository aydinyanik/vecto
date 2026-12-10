// Container parsing: header, chunk directory, chunk tables and the string table.
// Semantic rules on the records live in validate.cpp.

#include "vecto_runtime/character.hpp"

#include "clip_validate.hpp"        // GAME-034
#include "constraint_validate.hpp"  // GAME-020
#include "controls_validate.hpp"    // GAME-022
#include "validate.hpp"
#include "live_mesh_shared.hpp"  // GAME-011

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace vecto_runtime {

namespace {

std::uint16_t read_u16(const std::uint8_t* bytes) noexcept {
  std::uint16_t value;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

std::uint32_t read_u32(const std::uint8_t* bytes) noexcept {
  std::uint32_t value;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

std::uint64_t read_u64(const std::uint8_t* bytes) noexcept {
  std::uint64_t value;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

std::uint64_t align_up(std::uint64_t value) noexcept {
  return (value + (kAlignment - 1)) & ~static_cast<std::uint64_t>(kAlignment - 1);
}

LoadStatus failure(LoadError error, std::string message) {
  LoadStatus status;
  status.error = error;
  status.message = std::move(message);
  return status;
}

std::string tag_text(std::uint32_t tag) {
  std::string text;
  for (int shift = 0; shift < 32; shift += 8) {
    const auto character = static_cast<char>((tag >> shift) & 0xFFu);
    text += (character >= 0x20 && character < 0x7F) ? character : '?';
  }
  return text;
}

bool zero_bytes(const std::uint8_t* begin, std::uint64_t count) noexcept {
  for (std::uint64_t index = 0; index < count; ++index) {
    if (begin[index] != 0) {
      return false;
    }
  }
  return true;
}

// Reads the table directory of one chunk payload. `known` tables are filled into
// `out` and must have at least the given record sizes; later tables are skipped.
bool read_tables(const std::uint8_t* payload, std::uint32_t size, std::uint32_t tag,
                 TableView* const* out, const std::uint32_t* minimum_strides,
                 std::uint32_t known, LoadStatus& status) {
  const std::string chunk = tag_text(tag);
  if (size < kChunkHeaderSize) {
    status = failure(LoadError::corrupt, "chunk " + chunk + " is shorter than its table header");
    return false;
  }
  const std::uint32_t table_count = read_u32(payload);
  if (read_u32(payload + 4) != 0) {
    status = failure(LoadError::corrupt, "chunk " + chunk + " has a nonzero reserved field");
    return false;
  }
  if (table_count < known) {
    status = failure(LoadError::corrupt, "chunk " + chunk + " has " + std::to_string(table_count) +
                                             " tables; this version needs " + std::to_string(known));
    return false;
  }
  const std::uint64_t descriptors_end =
      kChunkHeaderSize + static_cast<std::uint64_t>(table_count) * kTableDescriptorSize;
  if (descriptors_end > size) {
    status = failure(LoadError::corrupt, "chunk " + chunk + " table directory exceeds the chunk");
    return false;
  }
  std::uint64_t position = descriptors_end;
  for (std::uint32_t index = 0; index < table_count; ++index) {
    const std::uint8_t* descriptor = payload + kChunkHeaderSize + index * kTableDescriptorSize;
    const std::uint32_t offset = read_u32(descriptor);
    const std::uint32_t count = read_u32(descriptor + 4);
    const std::uint32_t stride = read_u32(descriptor + 8);
    const std::string table = "chunk " + chunk + " table " + std::to_string(index);
    if (read_u32(descriptor + 12) != 0) {
      status = failure(LoadError::corrupt, table + " has a nonzero reserved field");
      return false;
    }
    const std::uint64_t expected = align_up(position);
    if (expected > size || offset != expected) {
      status = failure(LoadError::corrupt, table + " is not at the next aligned offset");
      return false;
    }
    if (!zero_bytes(payload + position, expected - position)) {
      status = failure(LoadError::corrupt, table + " is preceded by nonzero padding");
      return false;
    }
    const std::uint32_t minimum = index < known ? minimum_strides[index] : 1;
    if (stride < minimum) {
      status = failure(LoadError::corrupt, table + " has record size " + std::to_string(stride) +
                                               ", needs at least " + std::to_string(minimum));
      return false;
    }
    const std::uint64_t end = expected + static_cast<std::uint64_t>(count) * stride;
    if (end > size) {
      status = failure(LoadError::corrupt, table + " extends past the end of the chunk");
      return false;
    }
    if (index < known) {
      *out[index] = TableView{payload + offset, count, stride};
    }
    position = end;
  }
  if (position != size) {
    status = failure(LoadError::corrupt, "chunk " + chunk + " has bytes after its last table");
    return false;
  }
  return true;
}

bool valid_utf8(const std::uint8_t* text, std::uint32_t length) noexcept {
  std::uint32_t index = 0;
  while (index < length) {
    const std::uint8_t lead = text[index];
    if (lead == 0) {
      return false;
    }
    if (lead < 0x80) {
      ++index;
      continue;
    }
    std::uint32_t extra = 0;
    std::uint32_t code = 0;
    if ((lead & 0xE0u) == 0xC0u) {
      extra = 1;
      code = lead & 0x1Fu;
    } else if ((lead & 0xF0u) == 0xE0u) {
      extra = 2;
      code = lead & 0x0Fu;
    } else if ((lead & 0xF8u) == 0xF0u) {
      extra = 3;
      code = lead & 0x07u;
    } else {
      return false;
    }
    if (length - index <= extra) {
      return false;
    }
    for (std::uint32_t step = 1; step <= extra; ++step) {
      const std::uint8_t next = text[index + step];
      if ((next & 0xC0u) != 0x80u) {
        return false;
      }
      code = (code << 6) | (next & 0x3Fu);
    }
    static constexpr std::uint32_t kMinimum[4] = {0, 0x80, 0x800, 0x10000};
    if (code < kMinimum[extra] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
      return false;
    }
    index += extra + 1;
  }
  return true;
}

bool check_strings(const TableView& entries, const TableView& bytes, LoadStatus& status) {
  for (std::uint32_t index = 0; index < entries.count; ++index) {
    const auto entry = entries.get<StringEntry>(index);
    const std::uint64_t end = static_cast<std::uint64_t>(entry.offset) + entry.length;
    const std::string name = "string " + std::to_string(index);
    if (end >= bytes.count) {
      status = failure(LoadError::corrupt, name + " extends past the string bytes");
      return false;
    }
    if (bytes.data[end] != 0) {
      status = failure(LoadError::corrupt, name + " is not followed by a NUL byte");
      return false;
    }
    if (!valid_utf8(bytes.data + entry.offset, entry.length)) {
      status = failure(LoadError::invalid_data, name + " is not valid UTF-8 without NUL");
      return false;
    }
  }
  return true;
}

struct DirectoryEntry {
  std::uint32_t tag;
  std::uint32_t offset;
  std::uint32_t size;
};

}  // namespace

std::string_view Character::string(std::uint32_t index) const noexcept {
  if (index >= strings_.count) {
    return {};
  }
  const auto entry = strings_.get<StringEntry>(index);
  return {reinterpret_cast<const char*>(string_bytes_.data + entry.offset), entry.length};
}

std::uint32_t Character::find_node(std::string_view name) const noexcept {
  for (std::uint32_t index = 0; index < nodes_.count; ++index) {
    if (string(node(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

std::uint32_t Character::find_slot(std::string_view name) const noexcept {
  for (std::uint32_t index = 0; index < slots_.count; ++index) {
    if (string(slot(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

std::uint32_t Character::find_action(std::string_view name) const noexcept {
  for (std::uint32_t index = 0; index < actions_.count; ++index) {
    if (string(action(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

LoadStatus Character::load(std::span<const std::uint8_t> bytes, Character& out) {
  const std::uint8_t* data = bytes.data();
  const std::size_t size = bytes.size();
  if (size < 4) {
    return failure(LoadError::truncated, "file is shorter than the magic number");
  }
  if (read_u32(data) != kMagic) {
    return failure(LoadError::bad_magic, "not a Vecto Character file (magic is not VCHR)");
  }
  if (size < kHeaderSize) {
    return failure(LoadError::truncated, "file is shorter than the header");
  }
  Character character;
  character.bytes_ = bytes;
  character.major_ = read_u16(data + 4);
  character.minor_ = read_u16(data + 6);
  character.required_features_ = read_u64(data + 8);
  character.optional_features_ = read_u64(data + 16);
  const std::uint32_t chunk_count = read_u32(data + 24);
  const std::uint32_t total_size = read_u32(data + 28);
  const std::uint32_t directory_crc = read_u32(data + 32);

  if (character.major_ != kFormatMajor || character.minor_ != kFormatMinor) {
    return failure(LoadError::unsupported_version,
                   "format version " + std::to_string(character.major_) + "." +
                       std::to_string(character.minor_) + " is not supported; this runtime reads " +
                       std::to_string(kFormatMajor) + "." + std::to_string(kFormatMinor) +
                       " (re-export the character)");
  }
  if (size < total_size) {
    return failure(LoadError::truncated, "file has " + std::to_string(size) + " bytes; the header says " +
                                             std::to_string(total_size));
  }
  if (size != total_size) {
    return failure(LoadError::corrupt, "file has bytes after the size the header states");
  }
  if (read_u32(data + 36) != 0) {
    return failure(LoadError::corrupt, "header reserved field is nonzero");
  }
  const std::uint64_t directory_end =
      kHeaderSize + static_cast<std::uint64_t>(chunk_count) * kDirectoryEntrySize;
  if (directory_end > size) {
    return failure(LoadError::truncated, "chunk directory extends past the end of the file");
  }
  const auto directory_size = static_cast<std::size_t>(directory_end - kHeaderSize);
  if (crc32(data + kHeaderSize, directory_size) != directory_crc) {
    return failure(LoadError::checksum_mismatch, "chunk directory checksum does not match");
  }
  const std::uint64_t unknown_required = character.required_features_ & ~kKnownFeatures;
  if (unknown_required != 0) {
    for (unsigned bit = 0; bit < 64; ++bit) {
      if ((unknown_required >> bit) & 1u) {
        return failure(LoadError::unsupported_feature,
                       "file requires feature bit " + std::to_string(bit) +
                           ", which this runtime does not implement");
      }
    }
  }

  std::vector<DirectoryEntry> entries;
  entries.reserve(chunk_count);
  std::uint64_t position = directory_end;
  for (std::uint32_t index = 0; index < chunk_count; ++index) {
    const std::uint8_t* entry = data + kHeaderSize + static_cast<std::size_t>(index) * kDirectoryEntrySize;
    const DirectoryEntry chunk{read_u32(entry), read_u32(entry + 8), read_u32(entry + 12)};
    const std::uint32_t payload_crc = read_u32(entry + 16);
    const std::string name = "chunk " + tag_text(chunk.tag);
    if (read_u32(entry + 4) != 0 || read_u32(entry + 20) != 0) {
      return failure(LoadError::corrupt, name + " has nonzero flags or reserved fields");
    }
    const std::uint64_t expected = align_up(position);
    if (expected > size || chunk.offset != expected) {
      return failure(LoadError::corrupt, name + " is not at the next aligned offset");
    }
    if (!zero_bytes(data + position, expected - position)) {
      return failure(LoadError::corrupt, name + " is preceded by nonzero padding");
    }
    const std::uint64_t end = expected + chunk.size;
    if (end > size) {
      return failure(LoadError::truncated, name + " extends past the end of the file");
    }
    if (crc32(data + chunk.offset, chunk.size) != payload_crc) {
      return failure(LoadError::checksum_mismatch, name + " checksum does not match");
    }
    entries.push_back(chunk);
    position = end;
  }
  if (align_up(position) != size || !zero_bytes(data + position, size - position)) {
    return failure(LoadError::corrupt, "file does not end with zero padding after the last chunk");
  }
  {
    std::vector<std::uint32_t> tags;
    tags.reserve(entries.size());
    for (const auto& entry : entries) {
      tags.push_back(entry.tag);
    }
    std::sort(tags.begin(), tags.end());
    const auto duplicate = std::adjacent_find(tags.begin(), tags.end());
    if (duplicate != tags.end()) {
      return failure(LoadError::corrupt, "chunk " + tag_text(*duplicate) + " appears twice");
    }
  }

  LoadStatus status;
  bool seen_strs = false;
  bool seen_info = false;
  bool seen_node = false;
  for (const auto& entry : entries) {
    const std::uint8_t* payload = data + entry.offset;
    bool ok = true;
    if (entry.tag == tag::strs) {
      TableView* tables[] = {&character.strings_, &character.string_bytes_};
      const std::uint32_t strides[] = {sizeof(StringEntry), 1};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 2, status);
      seen_strs = true;
    } else if (entry.tag == tag::info) {
      TableView* tables[] = {&character.info_};
      const std::uint32_t strides[] = {sizeof(InfoRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
      seen_info = true;
    } else if (entry.tag == tag::node) {
      TableView* tables[] = {&character.nodes_};
      const std::uint32_t strides[] = {sizeof(NodeRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
      seen_node = true;
    } else if (entry.tag == tag::slot) {
      TableView* tables[] = {&character.slots_};
      const std::uint32_t strides[] = {sizeof(SlotRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
    } else if (entry.tag == tag::regn) {
      TableView* tables[] = {&character.pages_, &character.regions_};
      const std::uint32_t strides[] = {sizeof(PageRecord), sizeof(RegionRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 2, status);
    } else if (entry.tag == tag::atch) {
      TableView* tables[] = {&character.attachments_, &character.region_attachments_};
      const std::uint32_t strides[] = {sizeof(AttachmentRecord), sizeof(RegionAttachmentRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 2, status);
    } else if (entry.tag == tag::evnt) {
      TableView* tables[] = {&character.events_};
      const std::uint32_t strides[] = {sizeof(EventRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
    } else if (entry.tag == tag::actn) {
      TableView* tables[] = {&character.actions_, &character.tracks_, &character.keys_,
                             &character.event_keys_};
      const std::uint32_t strides[] = {sizeof(ActionRecord), sizeof(TrackRecord), sizeof(KeyRecord),
                                       sizeof(EventKeyRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 4, status);
    } else if (entry.tag == tag::cnst) {
      // GAME-020: the constraint program.
      TableView* tables[] = {&character.constraints_, &character.constraint_targets_, &character.bone_rests_};
      const std::uint32_t strides[] = {sizeof(ConstraintRecord), sizeof(ConstraintTargetRecord), sizeof(float)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 3, status);
      character.has_constraints_ = true;
    } else if (entry.tag == tag::mesh) {
      // GAME-010: mesh attachments.
      TableView* tables[] = {&character.meshes_, &character.mesh_vertices_, &character.mesh_triangles_};
      const std::uint32_t strides[] = {sizeof(MeshRecord), sizeof(MeshVertexRecord), sizeof(MeshTriangleRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 3, status);
    } else if (entry.tag == tag::wght) {
      // GAME-010: weights of mesh attachments.
      TableView* tables[] = {&character.skins_, &character.skin_bones_, &character.vertex_weights_};
      const std::uint32_t strides[] = {sizeof(SkinRecord), sizeof(SkinBoneRecord), sizeof(VertexWeightRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 3, status);
    } else if (entry.tag == tag::solv) {
      // GAME-011: Live Mesh solve meshes.
      TableView* tables[] = {&character.solve_bindings_, &character.solve_bones_,     &character.solve_meshes_,
                             &character.solve_vertices_, &character.solve_triangles_, &character.solve_edges_,
                             &character.solve_pins_,     &character.solved_meshes_,   &character.solve_points_};
      const std::uint32_t strides[] = {sizeof(SolveBindingRecord), sizeof(SolveBoneRecord),
                                       sizeof(SolveMeshRecord),    sizeof(SolveVertexRecord),
                                       sizeof(SolveTriangleRecord), sizeof(SolveEdgeRecord),
                                       sizeof(SolvePinRecord),     sizeof(SolvedMeshRecord),
                                       sizeof(SolvePointRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 9, status);
    } else if (entry.tag == tag::seqn) {
      // GAME-033: sequence attachments.
      TableView* tables[] = {&character.sequences_, &character.sequence_frames_};
      const std::uint32_t strides[] = {sizeof(SequenceRecord), sizeof(SequenceFrameRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 2, status);
    } else if (entry.tag == tag::skns) {
      // GAME-032: skins and the names of the sequence frames.
      TableView* tables[] = {&character.skin_sets_, &character.skin_entries_, &character.frame_names_};
      const std::uint32_t strides[] = {sizeof(SkinSetRecord), sizeof(SkinEntryRecord), sizeof(std::uint32_t)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 3, status);
    } else if (entry.tag == tag::corr) {
      // GAME-013: pose-driven corrections.
      TableView* tables[] = {&character.corrected_meshes_,   &character.correction_sets_,
                             &character.correction_drivers_, &character.correction_samples_,
                             &character.correction_shapes_,  &character.correction_deltas_};
      const std::uint32_t strides[] = {sizeof(CorrectedMeshRecord),   sizeof(CorrectionSetRecord),
                                       sizeof(CorrectionDriverRecord), sizeof(float),
                                       sizeof(CorrectionShapeRecord),  sizeof(CorrectionDeltaRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 6, status);
    } else if (entry.tag == tag::cfol) {
      // GAME-014: Curve Follow bindings.
      TableView* tables[] = {&character.follow_bindings_, &character.follow_bones_, &character.followed_meshes_,
                             &character.follow_points_};
      const std::uint32_t strides[] = {sizeof(FollowBindingRecord), sizeof(FollowBoneRecord),
                                       sizeof(FollowedMeshRecord), sizeof(FollowPointRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 4, status);
    } else if (entry.tag == tag::ctrl) {
      // GAME-022: controls, pose sets and path attachments.
      TableView* tables[] = {&character.controls_,     &character.pose_sets_, &character.poses_,
                             &character.pose_targets_, &character.pose_values_, &character.paths_,
                             &character.path_points_,  &character.path_follows_};
      const std::uint32_t strides[] = {sizeof(ControlRecord),    sizeof(PoseSetRecord),   sizeof(PoseRecord),
                                       sizeof(PoseTargetRecord), sizeof(PoseValueRecord), sizeof(PathRecord),
                                       sizeof(PathPointRecord),  sizeof(PathFollowRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 8, status);
    } else if (entry.tag == tag::clip) {
      // GAME-034: clip and bounds shapes.
      TableView* tables[] = {&character.shapes_, &character.shape_contours_, &character.shape_points_,
                             &character.clip_slots_};
      const std::uint32_t strides[] = {sizeof(ShapeRecord), sizeof(ShapeContourRecord), sizeof(ShapePointRecord),
                                       sizeof(ClipSlotRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 4, status);
    } else if (entry.tag == tag::pnts) {
      // GAME-034: attach points.
      TableView* tables[] = {&character.attach_points_};
      const std::uint32_t strides[] = {sizeof(AttachPointRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
    } else if (entry.tag == tag::dord) {
      // GAME-035: Draw Order entries.
      TableView* tables[] = {&character.draw_orders_};
      const std::uint32_t strides[] = {sizeof(DrawOrderRecord)};
      ok = read_tables(payload, entry.size, entry.tag, tables, strides, 1, status);
    }
    if (!ok) {
      return status;
    }
  }
  if (!seen_strs || !seen_info || !seen_node) {
    const char* missing = !seen_strs ? "STRS" : (!seen_info ? "INFO" : "NODE");
    return failure(LoadError::missing_chunk, std::string("required chunk ") + missing + " is missing");
  }
  if (character.info_.count != 1) {
    return failure(LoadError::invalid_data, "INFO must hold exactly one record");
  }
  if (!check_strings(character.strings_, character.string_bytes_, status)) {
    return status;
  }
  if (!validate_character(character, status)) {
    return status;
  }
  // GAME-020
  if (!validate_constraints(character, status)) {
    return status;
  }
  character.live_mesh_ = make_live_mesh_shared(character);  // GAME-011: factored later, lazily
  // GAME-022
  if (!validate_controls(character, status)) {
    return status;
  }
  // GAME-034
  if (!validate_clips(character, status)) {
    return status;
  }
  out = character;
  return status;
}

}  // namespace vecto_runtime
