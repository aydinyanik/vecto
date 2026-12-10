// JSON form writer: fixed member order, shortest round-trip numbers, two-space indent.

#include "vecto_runtime_tools/character_data.hpp"

#include "constraint_json.hpp"  // GAME-020
#include "control_json.hpp"     // GAME-022
#include "clip_json.hpp"        // GAME-034
#include "json_mesh.hpp"  // GAME-010
#include "json_solve.hpp"  // GAME-011
#include "json_sequence.hpp"  // GAME-033
#include "json_corrections.hpp"  // GAME-013
#include "json_curve_follow.hpp"  // GAME-014
#include "json_skins.hpp"  // GAME-032
#include "json_draw_order.hpp"  // GAME-035

#include <charconv>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace vecto_runtime::tools {

namespace {

using Members = std::vector<std::pair<std::string_view, std::string>>;

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

template <class Integer>
std::string integer(Integer value) {
  char buffer[24];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string quoted(std::string_view text) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      out += '\\';
      out += character;
    } else if (character == '\n') {
      out += "\\n";
    } else if (character == '\r') {
      out += "\\r";
    } else if (character == '\t') {
      out += "\\t";
    } else if (byte < 0x20) {
      out += "\\u00";
      out += kHex[byte >> 4];
      out += kHex[byte & 0x0F];
    } else {
      out += character;
    }
  }
  out += '"';
  return out;
}

std::string boolean(std::uint32_t value) {
  return value != 0 ? "true" : "false";
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

// An object whose members are already rendered for depth + 1.
std::string object(const Members& members, int depth) {
  std::string out = "{\n";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += padding(depth + 1) + quoted(members[index].first) + ": " + members[index].second;
    out += index + 1 < members.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "}";
}

std::string inline_object(const Members& members) {
  std::string out = "{";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += quoted(members[index].first) + ": " + members[index].second;
    if (index + 1 < members.size()) {
      out += ", ";
    }
  }
  return out + "}";
}

// An array whose items are already rendered for depth + 1.
std::string array(const std::vector<std::string>& items, int depth) {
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

std::string numbers(std::initializer_list<float> values) {
  std::string out = "[";
  bool first = true;
  for (const float value : values) {
    if (!first) {
      out += ", ";
    }
    out += number(value);
    first = false;
  }
  return out + "]";
}

class Writer final {
 public:
  explicit Writer(const CharacterData& data) : data_(data) {}

  std::string run() {
    Members members{
        {"info", info()},
        {"nodes", nodes()},
        {"slots", slots()},
        {"pages", pages()},
        {"regions", regions()},
        {"attachments", attachments()},
        {"events", events()},
        {"actions", actions()},
    };
    // GAME-020: the constraint program, only when it has entries (constraint_json.cpp).
    if (!data_.constraints.empty()) {
      members.emplace_back("constraints", write_constraint_json(data_));
    }
    if (!data_.solve_bindings.empty()) {
      members.emplace_back("solve", solve());  // GAME-011: written only with Live Mesh
    }
    // GAME-013: written last, only with a corrected mesh (json_corrections.cpp).
    if (!data_.corrected_meshes.empty()) {
      members.emplace_back("corrections", corrections_json::write_corrections(data_, 1));
    }
    // GAME-022: controls, pose sets and path follows, only when CTRL holds any (control_json.cpp).
    if (auto controls = control_json::write(data_); !controls.empty()) {
      members.emplace_back("controls", std::move(controls));
    }
    // GAME-014: after them, only with a Curve Follow binding (json_curve_follow.cpp).
    if (!data_.follow_bindings.empty()) {
      members.emplace_back("curve_follow", curve_follow());
    }
    // GAME-034: clips, bounds and attach points, each only when present (clip_json.cpp).
    for (auto& member : clip_json::write(data_)) {
      members.push_back(std::move(member));
    }
    // GAME-032: after them (before draw_order), only with a skin (json_skins.cpp).
    if (!data_.skin_sets.empty()) {
      members.emplace_back("skins", skins_json::write_skins(data_, 1));
    }
    // GAME-035: Draw Order entries, only when DORD holds any (json_draw_order.cpp).
    if (auto draw_order = draw_order_json::write(data_); !draw_order.empty()) {
      members.emplace_back("draw_order", std::move(draw_order));
    }
    return object(members, 0) + "\n";
  }

 private:
  // GAME-014: the "curve_follow" member, with the same id lists as "solve".
  std::string curve_follow() const {
    std::vector<std::string> node_ids;
    for (const NodeRecord& node : data_.nodes) {
      node_ids.push_back(text(node.id));
    }
    std::vector<std::string> mesh_ids(data_.meshes.size(), "null");
    for (const AttachmentRecord& attachment : data_.attachments) {
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh) && attachment.data < mesh_ids.size()) {
        mesh_ids[attachment.data] = text(attachment.id);
      }
    }
    return curve_follow_json::write_curve_follow(data_, node_ids, mesh_ids, 1);
  }

  // GAME-011: the "solve" member (json_solve.cpp).
  std::string solve() const {
    std::vector<std::string> node_ids;
    for (const NodeRecord& node : data_.nodes) {
      node_ids.push_back(text(node.id));
    }
    std::vector<std::string> mesh_ids(data_.meshes.size(), "null");
    for (const AttachmentRecord& attachment : data_.attachments) {
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh) && attachment.data < mesh_ids.size()) {
        mesh_ids[attachment.data] = text(attachment.id);
      }
    }
    return solve_json::write_solve(data_, node_ids, mesh_ids, 1);
  }

  std::string text(std::uint32_t index) const {
    return quoted(data_.text(index));
  }

  // Id of an element, or null for kNone.
  template <class Record>
  std::string id_of(const std::vector<Record>& records, std::uint32_t index) const {
    if (index >= records.size()) {
      return "null";
    }
    return text(records[index].id);
  }

  std::string info() const {
    const InfoRecord& record = data_.info;
    const Members members{
        {"format_version", quoted("0.1")},
        {"name", text(record.name)},
        {"exporter", text(record.exporter)},
        {"exporter_version", text(record.exporter_version)},
        {"source_hash", text(record.source_hash)},
        {"frame_rate", number(record.frame_rate)},
        {"bounds_x", number(record.bounds_x)},
        {"bounds_y", number(record.bounds_y)},
        {"bounds_width", number(record.bounds_width)},
        {"bounds_height", number(record.bounds_height)},
        {"alpha_mode", quoted(alpha_mode_name(static_cast<AlphaMode>(record.alpha_mode)))},
        {"export_mode", quoted(export_mode_name(static_cast<ExportMode>(record.export_mode)))},
    };
    return object(members, 1);
  }

  std::string nodes() const {
    std::vector<std::string> items;
    for (const NodeRecord& node : data_.nodes) {
      Members members{
          {"id", text(node.id)},
          {"name", text(node.name)},
          {"parent", id_of(data_.nodes, node.parent)},
          {"kind", quoted(node_kind_name(static_cast<NodeKind>(node.kind)))},
          {"translate_x", number(node.translate_x)},
          {"translate_y", number(node.translate_y)},
          {"rotate", number(node.rotate)},
          {"scale_x", number(node.scale_x)},
          {"scale_y", number(node.scale_y)},
      };
      if (node.kind == static_cast<std::uint32_t>(NodeKind::bone)) {
        members.emplace_back("length", number(node.length));
        members.emplace_back("stretch", number(node.stretch));
        members.emplace_back("preserve_area", number(node.preserve_area));
        members.emplace_back("max_width_change", number(node.max_width_change));
        members.emplace_back("joint_sharpness", number(node.joint_sharpness));
        members.emplace_back("joint_bias", number(node.joint_bias));
        members.emplace_back("limit", boolean(node.flags & kNodeFlagLimit));
        members.emplace_back("limit_min", number(node.limit_min));
        members.emplace_back("limit_max", number(node.limit_max));
        members.emplace_back("in_front", number(node.in_front));
      }
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string slots() const {
    std::vector<std::string> items;
    for (const SlotRecord& slot : data_.slots) {
      const Members members{
          {"id", text(slot.id)},
          {"name", text(slot.name)},
          {"node", id_of(data_.nodes, slot.node)},
          {"attachment", id_of(data_.attachments, slot.attachment)},
          {"color", numbers({slot.color_r, slot.color_g, slot.color_b, slot.color_a})},
          {"blend", quoted(blend_mode_name(static_cast<BlendMode>(slot.blend)))},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string pages() const {
    std::vector<std::string> items;
    for (const PageRecord& page : data_.pages) {
      const Members members{
          {"path", text(page.path)},
          {"width", integer(page.width)},
          {"height", integer(page.height)},
          {"scale", number(page.scale)},
          {"filter", quoted(texture_filter_name(static_cast<TextureFilter>(page.filter)))},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string regions() const {
    std::vector<std::string> items;
    for (const RegionRecord& region : data_.regions) {
      const Members members{
          {"id", text(region.id)},
          {"name", text(region.name)},
          {"page", integer(region.page)},
          {"x", integer(region.x)},
          {"y", integer(region.y)},
          {"width", integer(region.width)},
          {"height", integer(region.height)},
          {"rotated", boolean(region.rotated)},
          {"offset_x", integer(region.offset_x)},
          {"offset_y", integer(region.offset_y)},
          {"original_width", integer(region.original_width)},
          {"original_height", integer(region.original_height)},
          {"pivot_x", number(region.pivot_x)},
          {"pivot_y", number(region.pivot_y)},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string attachments() const {
    std::vector<std::string> items;
    for (const AttachmentRecord& attachment : data_.attachments) {
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
        // GAME-010: a mesh attachment; json_mesh.cpp writes its arrays.
        const MeshRecord& mesh = data_.meshes.at(attachment.data);
        std::vector<std::string> node_ids;
        for (const NodeRecord& node : data_.nodes) {
          node_ids.push_back(text(node.id));
        }
        Members members{
            {"id", text(attachment.id)},
            {"name", text(attachment.name)},
            {"kind", quoted(attachment_kind_name(AttachmentKind::mesh))},
            {"region", id_of(data_.regions, mesh.region)},
            {"node", id_of(data_.nodes, mesh.node)},
            {"color", numbers({mesh.color_r, mesh.color_g, mesh.color_b, mesh.color_a})},
        };
        for (auto& member : mesh_json::write_mesh_arrays(data_, attachment.data, node_ids, 3)) {
          members.push_back(std::move(member));
        }
        items.push_back(object(members, 2));
        continue;
      }
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        // GAME-033: a sequence attachment; json_sequence.cpp writes its frames.
        const SequenceRecord& sequence = data_.sequences.at(attachment.data);
        Members members{
            {"id", text(attachment.id)},
            {"name", text(attachment.name)},
            {"kind", quoted(attachment_kind_name(AttachmentKind::sequence))},
            {"rotate", number(sequence.rotate)},
            {"scale_x", number(sequence.scale_x)},
            {"scale_y", number(sequence.scale_y)},
            {"color", numbers({sequence.color_r, sequence.color_g, sequence.color_b, sequence.color_a})},
        };
        for (auto& member : sequence_json::write_sequence_members(data_, attachment.data, 3)) {
          members.push_back(std::move(member));
        }
        items.push_back(object(members, 2));
        continue;
      }
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::path)) {
        // GAME-022: a path attachment; control_json.cpp writes its points.
        const PathRecord& path = data_.paths.at(attachment.data);
        const Members members{
            {"id", text(attachment.id)},
            {"name", text(attachment.name)},
            {"kind", quoted(attachment_kind_name(AttachmentKind::path))},
            {"node", id_of(data_.nodes, path.node)},
            {"closed", boolean(path.closed)},
            {"points", control_json::write_path_points(data_, attachment.data)},
        };
        items.push_back(object(members, 2));
        continue;
      }
      const RegionAttachmentRecord& region = data_.region_attachments.at(attachment.data);
      const Members members{
          {"id", text(attachment.id)},
          {"name", text(attachment.name)},
          {"kind", quoted(attachment_kind_name(static_cast<AttachmentKind>(attachment.kind)))},
          {"region", id_of(data_.regions, region.region)},
          {"x", number(region.x)},
          {"y", number(region.y)},
          {"rotate", number(region.rotate)},
          {"scale_x", number(region.scale_x)},
          {"scale_y", number(region.scale_y)},
          {"color", numbers({region.color_r, region.color_g, region.color_b, region.color_a})},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string events() const {
    std::vector<std::string> items;
    for (const EventRecord& event : data_.events) {
      const Members members{
          {"id", text(event.id)},
          {"name", text(event.name)},
          {"integer", integer(event.integer)},
          {"number", number(event.number)},
          {"text", text(event.text)},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  std::string key(const KeyRecord& record, Channel channel) const {
    std::string value;
    if (channel == Channel::attachment) {
      value = record.value < 0 ? "null" : id_of(data_.attachments, static_cast<std::uint32_t>(record.value));
    } else if (channel == Channel::visible) {
      value = record.value != 0 ? "true" : "false";
    } else {
      value = number(record.value);
    }
    Members members{
        {"frame", number(record.frame)},
        {"value", value},
        {"interpolation", quoted(interpolation_name(static_cast<Interpolation>(record.interpolation)))},
    };
    if (record.interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
      members.emplace_back("curve", numbers({record.curve_x1, record.curve_y1, record.curve_x2, record.curve_y2}));
    }
    return inline_object(members);
  }

  std::string track(const TrackRecord& record) const {
    const auto channel = static_cast<Channel>(record.channel);
    const bool node = record.target_kind == static_cast<std::uint32_t>(TargetKind::node);
    std::vector<std::string> keys;
    for (std::uint32_t index = 0; index < record.key_count; ++index) {
      keys.push_back(key(data_.keys.at(record.first_key + index), channel));
    }
    // GAME-022: a control's value or a pose's weight.
    if (record.target_kind == kControlTargetKind || record.target_kind == kPoseTargetKind) {
      const bool pose = record.target_kind == kPoseTargetKind;
      const Members members{
          {pose ? "pose" : "control",
           pose ? text(data_.poses.at(record.target).id) : text(data_.controls.at(record.target).id)},
          {"channel", quoted(pose ? "weight" : record.channel == kControlChannelValueY ? "value_y" : "value_x")},
          {"keys", array(keys, 5)},
      };
      return object(members, 4);
    }
    // GAME-032: the Active Skin track.
    if (record.target_kind == kSkinTargetKind) {
      const Members active{
          {"channel", quoted("active_skin")},
          {"keys", array(keys, 5)},
      };
      return object(active, 4);
    }
    // GAME-020: a constraint's strength track.
    if (record.target_kind == kConstraintTargetKind) {
      const Members strength{
          {"constraint", text(data_.constraints.at(record.target).id)},
          {"channel", quoted(record.channel == kConstraintChannelProgress ? "progress" : "strength")},  // GAME-022
          {"keys", array(keys, 5)},
      };
      return object(strength, 4);
    }
    const Members members{
        {node ? "node" : "slot", node ? id_of(data_.nodes, record.target) : id_of(data_.slots, record.target)},
        {"channel", quoted(channel_name(channel))},
        {"keys", array(keys, 5)},
    };
    return object(members, 4);
  }

  std::string event_key(const EventKeyRecord& key) const {
    Members members{
        {"frame", number(key.frame)},
        {"event", id_of(data_.events, key.event)},
    };
    if ((key.flags & kEventKeyInteger) != 0) {
      members.emplace_back("integer", integer(key.integer));
    }
    if ((key.flags & kEventKeyNumber) != 0) {
      members.emplace_back("number", number(key.number));
    }
    if ((key.flags & kEventKeyText) != 0) {
      members.emplace_back("text", text(key.text));
    }
    return inline_object(members);
  }

  std::string actions() const {
    std::vector<std::string> items;
    for (const ActionRecord& action : data_.actions) {
      std::vector<std::string> track_items;
      for (std::uint32_t index = 0; index < action.track_count; ++index) {
        track_items.push_back(track(data_.tracks.at(action.first_track + index)));
      }
      std::vector<std::string> event_items;
      for (std::uint32_t index = 0; index < action.event_key_count; ++index) {
        event_items.push_back(event_key(data_.event_keys.at(action.first_event_key + index)));
      }
      const Members members{
          {"id", text(action.id)},
          {"name", text(action.name)},
          {"frame_rate", number(action.frame_rate)},
          {"duration", number(action.duration)},
          {"loop", boolean(action.loop)},
          {"root_motion_node", id_of(data_.nodes, action.root_motion_node)},
          {"tracks", array(track_items, 3)},
          {"events", array(event_items, 3)},
      };
      items.push_back(object(members, 2));
    }
    return array(items, 1);
  }

  const CharacterData& data_;
};

}  // namespace

std::string write_json(const CharacterData& data) {
  return Writer(data).run();
}

}  // namespace vecto_runtime::tools
