// JSON form reader (runtime/spec/format.md, section "JSON form").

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
#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <charconv>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto_runtime::tools {

namespace {

using json::Type;
using json::Value;

using IdMap = std::unordered_map<std::string, std::uint32_t>;
using NameFunction = std::string_view (*)(std::uint32_t);

template <class Enum, std::string_view (*Name)(Enum)>
std::string_view enum_name(std::uint32_t value) {
  return Name(static_cast<Enum>(value));
}

class Reader;

// The members of one JSON object. Every lookup marks a member used; finish() rejects
// members nobody asked for.
class Fields final {
 public:
  Fields(Reader& reader, const Value& object, std::string where);

  bool ok() const;
  const Value* required(std::string_view key);
  const Value* optional(std::string_view key);
  bool finish();

  bool number(std::string_view key, float& out);
  bool unsigned_integer(std::string_view key, std::uint32_t& out);
  bool signed_integer(std::string_view key, std::int32_t& out);
  bool boolean(std::string_view key, std::uint32_t& out);
  bool text(std::string_view key, std::uint32_t& out);
  bool choice(std::string_view key, NameFunction name, std::uint32_t limit, std::uint32_t& out);
  bool reference(std::string_view key, const IdMap& ids, bool nullable, std::uint32_t& out);
  bool color(float& r, float& g, float& b, float& a);

  const std::string& where() const {
    return where_;
  }

 private:
  Reader& reader_;
  const Value& object_;
  std::string where_;
  std::vector<bool> used_;
  bool valid_ = true;
};

class Reader final {
 public:
  explicit Reader(CharacterData& out) : out_(out) {}

  bool fail(const Value& at, const std::string& message) {
    if (error_.empty()) {
      error_ = "line " + std::to_string(at.line) + ", column " + std::to_string(at.column) + ": " + message;
    }
    return false;
  }

  std::uint32_t add_string(const std::string& value) {
    out_.strings.push_back(value);
    return static_cast<std::uint32_t>(out_.strings.size() - 1);
  }

  bool parse_number(const Value& value, const std::string& where, float& out) {
    if (value.type != Type::number) {
      return fail(value, where + " must be a number");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = parse_decimal(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " is out of the 32-bit float range");
    }
    return true;
  }

  template <class Integer>
  bool parse_integer(const Value& value, const std::string& where, Integer& out) {
    if (value.type != Type::number || value.text.find_first_of(".eE") != std::string::npos) {
      return fail(value, where + " must be an integer");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = std::from_chars(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " is out of range");
    }
    return true;
  }

  bool run(const Value& root) {
    if (root.type != Type::object) {
      return fail(root, "the document must be an object");
    }
    Fields top(*this, root, "document");
    const Value* info = top.required("info");
    const Value* nodes = top.required("nodes");
    const Value* slots = top.required("slots");
    const Value* pages = top.required("pages");
    const Value* regions = top.required("regions");
    const Value* attachments = top.required("attachments");
    const Value* events = top.required("events");
    const Value* actions = top.required("actions");
    const Value* constraints = top.optional("constraints");  // GAME-020
    const Value* solve = top.optional("solve");  // GAME-011: Live Mesh, only when present
    const Value* corrections = top.optional("corrections");  // GAME-013: only when present
    const Value* controls = top.optional("controls");        // GAME-022
    const Value* curve_follow = top.optional("curve_follow");  // GAME-014: only when present
    const Value* skins = top.optional("skins");  // GAME-032: only when present
    // GAME-034: clip_json.cpp.
    const Value* clips = top.optional("clips");
    const Value* bounds = top.optional("bounds");
    const Value* attach_points = top.optional("attach_points");
    const Value* draw_order = top.optional("draw_order");    // GAME-035
    if (!top.finish()) {
      return false;
    }
    // GAME-020: constraint ids first, for strength tracks (constraint_json.cpp).
    if (constraints != nullptr && !collect_constraint_ids(*constraints, constraint_ids_, error_)) {
      return false;
    }
    // GAME-022: control and pose ids first, for their tracks (control_json.cpp).
    if (controls != nullptr) {
      control_json::Problem problem;
      if (!control_json::collect_ids(*controls, control_ids_, pose_ids_, problem)) {
        return fail(*problem.at, problem.message);
      }
    }
    // Ids first, so that references may point forward.
    return collect_ids(*nodes, "nodes", node_ids_) && collect_ids(*slots, "slots", slot_ids_) &&
           collect_ids(*regions, "regions", region_ids_) &&
           collect_ids(*attachments, "attachments", attachment_ids_) &&
           collect_ids(*events, "events", event_ids_) && read_info(*info) && read_nodes(*nodes) &&
           read_slots(*slots) && read_pages(*pages) && read_regions(*regions) &&
           read_attachments(*attachments) && read_events(*events) && read_actions(*actions) &&
           (constraints == nullptr || read_constraint_json(*constraints, node_ids_, out_, error_)) &&  // GAME-020
           (solve == nullptr || read_solve(*solve)) &&  // GAME-011
           (corrections == nullptr || read_corrections(*corrections)) &&  // GAME-013
           (controls == nullptr || read_controls(*controls)) &&  // GAME-022
           (curve_follow == nullptr || read_curve_follow(*curve_follow)) &&  // GAME-014
           (skins == nullptr || read_skins(*skins)) &&  // GAME-032
           read_clips(clips, bounds, attach_points) &&  // GAME-034
           (draw_order == nullptr || read_draw_order(*draw_order));  // GAME-035
  }

  // GAME-032: the "skins" member (json_skins.cpp), after the sequence attachments it names.
  bool read_skins(const Value& skins) {
    const Value* at = nullptr;
    std::string message;
    if (!skins_json::read_skins(skins, slot_ids_, attachment_ids_, out_, at, message)) {
      return fail(at != nullptr ? *at : skins, message);
    }
    return true;
  }

  // GAME-014: the "curve_follow" member (json_curve_follow.cpp), after the attachments it names.
  bool read_curve_follow(const Value& list) {
    const Value* at = nullptr;
    std::string message;
    if (!curve_follow_json::read_curve_follow(list, node_ids_, attachment_ids_, out_, at, message)) {
      return fail(at != nullptr ? *at : list, message);
    }
    return true;
  }

  // GAME-034: members "clips", "bounds" and "attach_points" (clip_json.cpp).
  bool read_clips(const Value* clips, const Value* bounds, const Value* attach_points) {
    clip_json::Problem problem;
    if (!clip_json::read(clips, bounds, attach_points, node_ids_, slot_ids_, out_, problem)) {
      return fail(*problem.at, problem.message);
    }
    return true;
  }

  // GAME-035: the "draw_order" member (json_draw_order.cpp), after the nodes and slots.
  bool read_draw_order(const Value& list) {
    draw_order_json::Problem problem;
    if (!draw_order_json::read(list, node_ids_, slot_ids_, out_, problem)) {
      return fail(problem.at != nullptr ? *problem.at : list, problem.message);
    }
    return true;
  }

  // GAME-013: the "corrections" member (json_corrections.cpp), after the attachments it names.
  bool read_corrections(const Value& corrections) {
    const Value* at = nullptr;
    std::string message;
    if (!corrections_json::read_corrections(corrections, node_ids_, attachment_ids_, out_, at, message)) {
      return fail(at != nullptr ? *at : corrections, message);
    }
    return true;
  }

  // GAME-011: the "solve" member (json_solve.cpp), after the attachments it names.
  bool read_solve(const Value& solve) {
    solve_json::Problem problem;
    if (!solve_json::read_solve(solve, node_ids_, attachment_ids_, out_, problem)) {
      return fail(problem.at != nullptr ? *problem.at : solve, problem.message);
    }
    return true;
  }

  // GAME-022: member "controls" (control_json.cpp).
  bool read_controls(const Value& controls) {
    control_json::Problem problem;
    const control_json::References references{node_ids_, slot_ids_, attachment_ids_, constraint_ids_, control_ids_};
    if (!control_json::read(controls, references, out_, problem)) {
      return fail(*problem.at, problem.message);
    }
    return true;
  }

  const std::string& error() const {
    return error_;
  }

 private:
  bool array(const Value& value, const std::string& where) {
    if (value.type != Type::array) {
      return fail(value, where + " must be an array");
    }
    return true;
  }

  bool collect_ids(const Value& list, const std::string& where, IdMap& ids) {
    if (!array(list, where)) {
      return false;
    }
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      const Value& item = list.items[index];
      if (item.type != Type::object) {
        return fail(item, where + " items must be objects");
      }
      for (const auto& [key, value] : item.members) {
        if (key == "id") {
          if (value.type != Type::string) {
            return fail(value, where + " id must be a string");
          }
          if (!ids.emplace(value.text, static_cast<std::uint32_t>(index)).second) {
            return fail(value, "duplicate id '" + value.text + "' in " + where);
          }
        }
      }
    }
    return true;
  }

  bool read_info(const Value& value) {
    if (value.type != Type::object) {
      return fail(value, "info must be an object");
    }
    Fields fields(*this, value, "info");
    InfoRecord& info = out_.info;
    const Value* version = fields.required("format_version");
    if (version != nullptr && (version->type != Type::string || version->text != "0.1")) {
      return fail(*version, "info.format_version must be \"0.1\"");
    }
    fields.text("name", info.name);
    fields.text("exporter", info.exporter);
    fields.text("exporter_version", info.exporter_version);
    fields.text("source_hash", info.source_hash);
    fields.number("frame_rate", info.frame_rate);
    fields.number("bounds_x", info.bounds_x);
    fields.number("bounds_y", info.bounds_y);
    fields.number("bounds_width", info.bounds_width);
    fields.number("bounds_height", info.bounds_height);
    fields.choice("alpha_mode", enum_name<AlphaMode, alpha_mode_name>, 2, info.alpha_mode);
    fields.choice("export_mode", enum_name<ExportMode, export_mode_name>, 4, info.export_mode);
    return fields.finish();
  }

  bool read_nodes(const Value& list) {
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "nodes[" + std::to_string(index) + "]");
      NodeRecord node{};
      fields.text("id", node.id);
      fields.text("name", node.name);
      fields.reference("parent", node_ids_, true, node.parent);
      fields.choice("kind", enum_name<NodeKind, node_kind_name>, 4, node.kind);
      fields.number("translate_x", node.translate_x);
      fields.number("translate_y", node.translate_y);
      fields.number("rotate", node.rotate);
      fields.number("scale_x", node.scale_x);
      fields.number("scale_y", node.scale_y);
      node.length = bone_default::length;
      node.stretch = bone_default::stretch;
      node.preserve_area = bone_default::preserve_area;
      node.max_width_change = bone_default::max_width_change;
      node.joint_sharpness = bone_default::joint_sharpness;
      node.joint_bias = bone_default::joint_bias;
      node.limit_min = bone_default::limit_min;
      node.limit_max = bone_default::limit_max;
      node.in_front = bone_default::in_front;
      node.flags = 0;
      if (fields.ok() && node.kind == static_cast<std::uint32_t>(NodeKind::bone)) {
        std::uint32_t limit = 0;
        fields.number("length", node.length);
        fields.number("stretch", node.stretch);
        fields.number("preserve_area", node.preserve_area);
        fields.number("max_width_change", node.max_width_change);
        fields.number("joint_sharpness", node.joint_sharpness);
        fields.number("joint_bias", node.joint_bias);
        fields.boolean("limit", limit);
        fields.number("limit_min", node.limit_min);
        fields.number("limit_max", node.limit_max);
        fields.number("in_front", node.in_front);
        node.flags = limit != 0 ? kNodeFlagLimit : 0;
      }
      if (!fields.finish()) {
        return false;
      }
      out_.nodes.push_back(node);
    }
    return true;
  }

  bool read_slots(const Value& list) {
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "slots[" + std::to_string(index) + "]");
      SlotRecord slot{};
      fields.text("id", slot.id);
      fields.text("name", slot.name);
      fields.reference("node", node_ids_, false, slot.node);
      fields.reference("attachment", attachment_ids_, true, slot.attachment);
      fields.color(slot.color_r, slot.color_g, slot.color_b, slot.color_a);
      fields.choice("blend", enum_name<BlendMode, blend_mode_name>, 4, slot.blend);
      if (!fields.finish()) {
        return false;
      }
      out_.slots.push_back(slot);
    }
    return true;
  }

  bool read_pages(const Value& list) {
    if (!array(list, "pages")) {
      return false;
    }
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "pages[" + std::to_string(index) + "]");
      PageRecord page{};
      fields.text("path", page.path);
      fields.unsigned_integer("width", page.width);
      fields.unsigned_integer("height", page.height);
      fields.number("scale", page.scale);
      fields.choice("filter", enum_name<TextureFilter, texture_filter_name>, 2, page.filter);
      if (!fields.finish()) {
        return false;
      }
      out_.pages.push_back(page);
    }
    return true;
  }

  bool read_regions(const Value& list) {
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "regions[" + std::to_string(index) + "]");
      RegionRecord region{};
      fields.text("id", region.id);
      fields.text("name", region.name);
      fields.unsigned_integer("page", region.page);
      fields.unsigned_integer("x", region.x);
      fields.unsigned_integer("y", region.y);
      fields.unsigned_integer("width", region.width);
      fields.unsigned_integer("height", region.height);
      fields.boolean("rotated", region.rotated);
      fields.unsigned_integer("offset_x", region.offset_x);
      fields.unsigned_integer("offset_y", region.offset_y);
      fields.unsigned_integer("original_width", region.original_width);
      fields.unsigned_integer("original_height", region.original_height);
      fields.number("pivot_x", region.pivot_x);
      fields.number("pivot_y", region.pivot_y);
      if (!fields.finish()) {
        return false;
      }
      out_.regions.push_back(region);
    }
    return true;
  }

  bool read_attachments(const Value& list) {
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "attachments[" + std::to_string(index) + "]");
      AttachmentRecord attachment{};
      fields.text("id", attachment.id);
      fields.text("name", attachment.name);
      fields.choice("kind", enum_name<AttachmentKind, attachment_kind_name>, 8, attachment.kind);
      if (fields.ok() && attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
        // GAME-010: a mesh attachment; json_mesh.cpp reads its arrays.
        MeshRecord mesh{};
        fields.reference("region", region_ids_, false, mesh.region);
        fields.reference("node", node_ids_, false, mesh.node);
        fields.color(mesh.color_r, mesh.color_g, mesh.color_b, mesh.color_a);
        const Value* vertices = fields.required("vertices");
        const Value* triangles = fields.required("triangles");
        const Value* bones = fields.required("bones");
        const Value* weights = fields.required("weights");
        if (!fields.finish()) {
          return false;
        }
        mesh_json::Problem problem;
        if (!mesh_json::read_mesh(*vertices, *triangles, *bones, *weights, node_ids_, fields.where(), mesh, out_,
                                  problem)) {
          return fail(*problem.at, problem.message);
        }
        attachment.data = static_cast<std::uint32_t>(out_.meshes.size() - 1);
        out_.attachments.push_back(attachment);
        continue;
      }
      if (fields.ok() && attachment.kind == static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        // GAME-033: a sequence attachment; json_sequence.cpp reads its frames.
        SequenceRecord sequence{};
        fields.number("rotate", sequence.rotate);
        fields.number("scale_x", sequence.scale_x);
        fields.number("scale_y", sequence.scale_y);
        fields.color(sequence.color_r, sequence.color_g, sequence.color_b, sequence.color_a);
        const Value* setup_frame = fields.required("setup_frame");
        const Value* frames = fields.required("frames");
        if (!fields.finish()) {
          return false;
        }
        sequence_json::Problem problem;
        if (!sequence_json::read_sequence(*setup_frame, *frames, region_ids_, fields.where(), sequence, out_,
                                          problem)) {
          return fail(*problem.at, problem.message);
        }
        attachment.data = static_cast<std::uint32_t>(out_.sequences.size() - 1);
        out_.attachments.push_back(attachment);
        continue;
      }
      if (fields.ok() && attachment.kind == static_cast<std::uint32_t>(AttachmentKind::path)) {
        // GAME-022: a path attachment; control_json.cpp reads its points.
        PathRecord path{};
        fields.reference("node", node_ids_, false, path.node);
        fields.boolean("closed", path.closed);
        const Value* points = fields.required("points");
        if (!fields.finish()) {
          return false;
        }
        control_json::Problem problem;
        if (!control_json::read_path_points(*points, fields.where(), path, out_, problem)) {
          return fail(*problem.at, problem.message);
        }
        attachment.data = static_cast<std::uint32_t>(out_.paths.size() - 1);
        out_.attachments.push_back(attachment);
        continue;
      }
      if (fields.ok() && attachment.kind != static_cast<std::uint32_t>(AttachmentKind::region)) {
        return fail(list.items[index], fields.where() + ": kind " +
                                           std::string(attachment_kind_name(static_cast<AttachmentKind>(attachment.kind))) +
                                           " is not supported by format 0.1");
      }
      RegionAttachmentRecord region{};
      fields.reference("region", region_ids_, false, region.region);
      fields.number("x", region.x);
      fields.number("y", region.y);
      fields.number("rotate", region.rotate);
      fields.number("scale_x", region.scale_x);
      fields.number("scale_y", region.scale_y);
      fields.color(region.color_r, region.color_g, region.color_b, region.color_a);
      if (!fields.finish()) {
        return false;
      }
      attachment.data = static_cast<std::uint32_t>(out_.region_attachments.size());
      out_.attachments.push_back(attachment);
      out_.region_attachments.push_back(region);
    }
    return true;
  }

  bool read_events(const Value& list) {
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      Fields fields(*this, list.items[index], "events[" + std::to_string(index) + "]");
      EventRecord event{};
      fields.text("id", event.id);
      fields.text("name", event.name);
      fields.signed_integer("integer", event.integer);
      fields.number("number", event.number);
      fields.text("text", event.text);
      if (!fields.finish()) {
        return false;
      }
      out_.events.push_back(event);
    }
    return true;
  }

  bool read_actions(const Value& list);
  bool read_track(const Value& value, const std::string& where);
  bool read_constraint_track(Fields& fields, const Value& value, const std::string& where);  // GAME-020
  bool read_control_track(Fields& fields, bool pose, const std::string& where);              // GAME-022
  bool read_skin_track(const Value& value, const std::string& where);                          // GAME-032
  bool read_key(const Value& value, const std::string& where, Channel channel);
  bool read_event_key(const Value& value, const std::string& where);

  CharacterData& out_;
  std::string error_;
  IdMap node_ids_;
  IdMap slot_ids_;
  IdMap region_ids_;
  IdMap attachment_ids_;
  IdMap event_ids_;
  IdMap constraint_ids_;  // GAME-020
  IdMap control_ids_;     // GAME-022
  IdMap pose_ids_;        // GAME-022
};

Fields::Fields(Reader& reader, const Value& object, std::string where)
    : reader_(reader), object_(object), where_(std::move(where)) {
  if (object.type != Type::object) {
    valid_ = reader_.fail(object, where_ + " must be an object");
    return;
  }
  used_.assign(object.members.size(), false);
  for (std::size_t index = 0; index < object.members.size(); ++index) {
    for (std::size_t other = index + 1; other < object.members.size(); ++other) {
      if (object.members[index].first == object.members[other].first) {
        valid_ = reader_.fail(object.members[other].second,
                              where_ + ": member '" + object.members[index].first + "' appears twice");
        return;
      }
    }
  }
}

bool Fields::ok() const {
  return valid_;
}

const Value* Fields::optional(std::string_view key) {
  if (!valid_) {
    return nullptr;
  }
  for (std::size_t index = 0; index < object_.members.size(); ++index) {
    if (object_.members[index].first == key) {
      used_[index] = true;
      return &object_.members[index].second;
    }
  }
  return nullptr;
}

const Value* Fields::required(std::string_view key) {
  const Value* value = optional(key);
  if (value == nullptr && valid_) {
    valid_ = reader_.fail(object_, where_ + ": member '" + std::string(key) + "' is missing");
  }
  return value;
}

bool Fields::finish() {
  if (!valid_) {
    return false;
  }
  for (std::size_t index = 0; index < used_.size(); ++index) {
    if (!used_[index]) {
      valid_ = reader_.fail(object_.members[index].second,
                            where_ + ": unknown member '" + object_.members[index].first + "'");
      return false;
    }
  }
  return true;
}

bool Fields::number(std::string_view key, float& out) {
  const Value* value = required(key);
  if (value != nullptr && !reader_.parse_number(*value, where_ + "." + std::string(key), out)) {
    valid_ = false;
  }
  return valid_;
}

bool Fields::unsigned_integer(std::string_view key, std::uint32_t& out) {
  const Value* value = required(key);
  if (value != nullptr && !reader_.parse_integer(*value, where_ + "." + std::string(key), out)) {
    valid_ = false;
  }
  return valid_;
}

bool Fields::signed_integer(std::string_view key, std::int32_t& out) {
  const Value* value = required(key);
  if (value != nullptr && !reader_.parse_integer(*value, where_ + "." + std::string(key), out)) {
    valid_ = false;
  }
  return valid_;
}

bool Fields::boolean(std::string_view key, std::uint32_t& out) {
  const Value* value = required(key);
  if (value == nullptr) {
    return valid_;
  }
  if (value->type != Type::boolean) {
    valid_ = reader_.fail(*value, where_ + "." + std::string(key) + " must be true or false");
    return valid_;
  }
  out = value->boolean ? 1u : 0u;
  return valid_;
}

bool Fields::text(std::string_view key, std::uint32_t& out) {
  const Value* value = required(key);
  if (value == nullptr) {
    return valid_;
  }
  if (value->type != Type::string) {
    valid_ = reader_.fail(*value, where_ + "." + std::string(key) + " must be a string");
    return valid_;
  }
  out = reader_.add_string(value->text);
  return valid_;
}

bool Fields::choice(std::string_view key, NameFunction name, std::uint32_t limit, std::uint32_t& out) {
  const Value* value = required(key);
  if (value == nullptr) {
    return valid_;
  }
  if (value->type == Type::string) {
    for (std::uint32_t option = 0; option < limit; ++option) {
      const std::string_view candidate = name(option);
      if (!candidate.empty() && candidate == value->text) {
        out = option;
        return valid_;
      }
    }
  }
  valid_ = reader_.fail(*value, where_ + "." + std::string(key) + " is not a known name");
  return valid_;
}

bool Fields::reference(std::string_view key, const IdMap& ids, bool nullable, std::uint32_t& out) {
  const Value* value = required(key);
  if (value == nullptr) {
    return valid_;
  }
  if (value->type == Type::null && nullable) {
    out = kNone;
    return valid_;
  }
  if (value->type != Type::string) {
    valid_ = reader_.fail(*value, where_ + "." + std::string(key) +
                                      (nullable ? " must be an id or null" : " must be an id"));
    return valid_;
  }
  const auto found = ids.find(value->text);
  if (found == ids.end()) {
    valid_ = reader_.fail(*value, where_ + "." + std::string(key) + ": no element has the id '" +
                                      value->text + "'");
    return valid_;
  }
  out = found->second;
  return valid_;
}

bool Fields::color(float& r, float& g, float& b, float& a) {
  const Value* value = required("color");
  if (value == nullptr) {
    return valid_;
  }
  if (value->type != Type::array || value->items.size() != 4) {
    valid_ = reader_.fail(*value, where_ + ".color must be an array of four numbers");
    return valid_;
  }
  float* channels[4] = {&r, &g, &b, &a};
  for (std::size_t index = 0; index < 4 && valid_; ++index) {
    valid_ = reader_.parse_number(value->items[index], where_ + ".color", *channels[index]);
  }
  return valid_;
}

bool Reader::read_actions(const Value& list) {
  if (!array(list, "actions")) {
    return false;
  }
  IdMap action_ids;
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const std::string where = "actions[" + std::to_string(index) + "]";
    Fields fields(*this, list.items[index], where);
    ActionRecord action{};
    fields.text("id", action.id);
    fields.text("name", action.name);
    fields.number("frame_rate", action.frame_rate);
    fields.number("duration", action.duration);
    fields.boolean("loop", action.loop);
    fields.reference("root_motion_node", node_ids_, true, action.root_motion_node);
    const Value* tracks = fields.required("tracks");
    const Value* events = fields.required("events");
    if (!fields.finish()) {
      return false;
    }
    if (!array(*tracks, where + ".tracks") || !array(*events, where + ".events")) {
      return false;
    }
    if (!action_ids.emplace(std::string(out_.text(action.id)), 0).second) {
      return fail(list.items[index], "duplicate id '" + std::string(out_.text(action.id)) + "' in actions");
    }
    action.first_track = static_cast<std::uint32_t>(out_.tracks.size());
    action.track_count = static_cast<std::uint32_t>(tracks->items.size());
    action.first_event_key = static_cast<std::uint32_t>(out_.event_keys.size());
    action.event_key_count = static_cast<std::uint32_t>(events->items.size());
    out_.actions.push_back(action);
    for (std::size_t track = 0; track < tracks->items.size(); ++track) {
      if (!read_track(tracks->items[track], where + ".tracks[" + std::to_string(track) + "]")) {
        return false;
      }
    }
    for (std::size_t key = 0; key < events->items.size(); ++key) {
      if (!read_event_key(events->items[key], where + ".events[" + std::to_string(key) + "]")) {
        return false;
      }
    }
  }
  return true;
}

bool Reader::read_track(const Value& value, const std::string& where) {
  // GAME-032: an Active Skin track names no target, only its channel.
  if (value.type == Type::object) {
    for (const auto& [name, member] : value.members) {
      if (name == "channel" && member.type == Type::string && member.text == "active_skin") {
        return read_skin_track(value, where);
      }
    }
  }
  Fields fields(*this, value, where);
  TrackRecord track{};
  const Value* node = fields.optional("node");
  const Value* slot = fields.optional("slot");
  const Value* constraint = fields.optional("constraint");  // GAME-020
  if (!fields.ok()) {
    return false;
  }
  if (constraint != nullptr) {
    if (node != nullptr || slot != nullptr) {
      return fail(value, where + " must name exactly one of 'node', 'slot' and 'constraint'");
    }
    return read_constraint_track(fields, value, where);
  }
  // GAME-022: a control's value track or a pose's weight track.
  const Value* control = fields.optional("control");
  const Value* pose = fields.optional("pose");
  if (control != nullptr || pose != nullptr) {
    if (node != nullptr || slot != nullptr || (control != nullptr && pose != nullptr)) {
      return fail(value, where + " must name exactly one of 'node', 'slot', 'constraint', 'control' and 'pose'");
    }
    return read_control_track(fields, pose != nullptr, where);
  }
  if ((node == nullptr) == (slot == nullptr)) {
    return fail(value, where + " must name exactly one of 'node' and 'slot'");
  }
  if (node != nullptr) {
    track.target_kind = static_cast<std::uint32_t>(TargetKind::node);
    fields.reference("node", node_ids_, false, track.target);
  } else {
    track.target_kind = static_cast<std::uint32_t>(TargetKind::slot);
    fields.reference("slot", slot_ids_, false, track.target);
  }
  fields.choice("channel", enum_name<Channel, channel_name>, 24 /* GAME-033: was 22 */, track.channel);
  const Value* keys = fields.required("keys");
  if (!fields.finish()) {
    return false;
  }
  const auto channel = static_cast<Channel>(track.channel);
  if (node != nullptr ? !is_node_channel(channel) : !is_slot_channel(channel)) {
    return fail(value, where + ": channel " + std::string(channel_name(channel)) +
                           " does not belong to a " + (node != nullptr ? "node" : "slot"));
  }
  if (!array(*keys, where + ".keys")) {
    return false;
  }
  track.first_key = static_cast<std::uint32_t>(out_.keys.size());
  track.key_count = static_cast<std::uint32_t>(keys->items.size());
  out_.tracks.push_back(track);
  for (std::size_t key = 0; key < keys->items.size(); ++key) {
    if (!read_key(keys->items[key], where + ".keys[" + std::to_string(key) + "]", channel)) {
      return false;
    }
  }
  return true;
}

// GAME-032: an Active Skin track (runtime/spec/format.md, "Skins"): skin indices or -1, step keys.
bool Reader::read_skin_track(const Value& value, const std::string& where) {
  Fields fields(*this, value, where);
  (void)fields.required("channel");
  const Value* keys = fields.required("keys");
  if (!fields.finish() || !array(*keys, where + ".keys")) {
    return false;
  }
  TrackRecord track{};
  track.target_kind = kSkinTargetKind;
  track.target = 0;
  track.channel = kSkinChannelActive;
  track.first_key = static_cast<std::uint32_t>(out_.keys.size());
  track.key_count = static_cast<std::uint32_t>(keys->items.size());
  out_.tracks.push_back(track);
  for (std::size_t key = 0; key < keys->items.size(); ++key) {
    if (!read_key(keys->items[key], where + ".keys[" + std::to_string(key) + "]", Channel::translate_x)) {
      return false;
    }
  }
  return true;
}

// GAME-020: a strength track of a constraint entry (runtime/spec/format.md, "Constraints").
bool Reader::read_constraint_track(Fields& fields, const Value& value, const std::string& where) {
  TrackRecord track{};
  track.target_kind = kConstraintTargetKind;
  fields.reference("constraint", constraint_ids_, false, track.target);
  const Value* channel = fields.required("channel");
  const Value* keys = fields.required("keys");
  if (!fields.finish()) {
    return false;
  }
  // GAME-022: or "progress" (Path Follow).
  const bool progress = channel->type == Type::string && channel->text == "progress";
  if (!progress && (channel->type != Type::string || channel->text != "strength")) {
    return fail(*channel, where + ".channel of a constraint track must be \"strength\" or \"progress\"");
  }
  track.channel = progress ? kConstraintChannelProgress : kConstraintChannelStrength;
  if (!array(*keys, where + ".keys")) {
    return false;
  }
  track.first_key = static_cast<std::uint32_t>(out_.keys.size());
  track.key_count = static_cast<std::uint32_t>(keys->items.size());
  out_.tracks.push_back(track);
  for (std::size_t key = 0; key < keys->items.size(); ++key) {
    if (!read_key(keys->items[key], where + ".keys[" + std::to_string(key) + "]", Channel::translate_x)) {
      return false;
    }
  }
  (void)value;
  return true;
}

// GAME-022: a control's value track ("value_x", "value_y") or a pose's weight track
// (runtime/spec/format.md, "Controls, poses and paths").
bool Reader::read_control_track(Fields& fields, bool pose, const std::string& where) {
  TrackRecord track{};
  track.target_kind = pose ? kPoseTargetKind : kControlTargetKind;
  fields.reference(pose ? "pose" : "control", pose ? pose_ids_ : control_ids_, false, track.target);
  const Value* channel = fields.required("channel");
  const Value* keys = fields.required("keys");
  if (!fields.finish()) {
    return false;
  }
  const bool text = channel->type == Type::string;
  if (pose) {
    if (!text || channel->text != "weight") {
      return fail(*channel, where + ".channel of a pose track must be \"weight\"");
    }
    track.channel = kPoseChannelWeight;
  } else {
    if (!text || (channel->text != "value_x" && channel->text != "value_y")) {
      return fail(*channel, where + ".channel of a control track must be \"value_x\" or \"value_y\"");
    }
    track.channel = channel->text == "value_x" ? kControlChannelValueX : kControlChannelValueY;
  }
  if (!array(*keys, where + ".keys")) {
    return false;
  }
  track.first_key = static_cast<std::uint32_t>(out_.keys.size());
  track.key_count = static_cast<std::uint32_t>(keys->items.size());
  out_.tracks.push_back(track);
  for (std::size_t key = 0; key < keys->items.size(); ++key) {
    if (!read_key(keys->items[key], where + ".keys[" + std::to_string(key) + "]", Channel::translate_x)) {
      return false;
    }
  }
  return true;
}

bool Reader::read_key(const Value& value, const std::string& where, Channel channel) {
  Fields fields(*this, value, where);
  KeyRecord key{};
  fields.number("frame", key.frame);
  if (channel == Channel::attachment) {
    std::uint32_t attachment = kNone;
    fields.reference("value", attachment_ids_, true, attachment);
    key.value = attachment == kNone ? -1.0f : static_cast<float>(attachment);
  } else if (channel == Channel::visible) {
    std::uint32_t visible = 0;
    fields.boolean("value", visible);
    key.value = visible != 0 ? 1.0f : 0.0f;
  } else {
    fields.number("value", key.value);
  }
  fields.choice("interpolation", enum_name<Interpolation, interpolation_name>, 3, key.interpolation);
  if (fields.ok() && key.interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
    const Value* curve = fields.required("curve");
    if (curve != nullptr) {
      if (curve->type != Type::array || curve->items.size() != 4) {
        return fail(*curve, where + ".curve must be an array of four numbers");
      }
      float* points[4] = {&key.curve_x1, &key.curve_y1, &key.curve_x2, &key.curve_y2};
      for (std::size_t index = 0; index < 4; ++index) {
        if (!parse_number(curve->items[index], where + ".curve", *points[index])) {
          return false;
        }
      }
    }
  }
  if (!fields.finish()) {
    return false;
  }
  out_.keys.push_back(key);
  return true;
}

bool Reader::read_event_key(const Value& value, const std::string& where) {
  Fields fields(*this, value, where);
  EventKeyRecord key{};
  key.text = kNone;
  fields.number("frame", key.frame);
  fields.reference("event", event_ids_, false, key.event);
  if (fields.optional("integer") != nullptr) {
    key.flags |= kEventKeyInteger;
    fields.signed_integer("integer", key.integer);
  }
  if (fields.optional("number") != nullptr) {
    key.flags |= kEventKeyNumber;
    fields.number("number", key.number);
  }
  if (fields.optional("text") != nullptr) {
    key.flags |= kEventKeyText;
    fields.text("text", key.text);
  }
  if (!fields.finish()) {
    return false;
  }
  out_.event_keys.push_back(key);
  return true;
}

}  // namespace

bool read_json(std::string_view text, CharacterData& out, std::string& error) {
  json::Value root;
  if (!json::parse(text, root, error)) {
    return false;
  }
  out = CharacterData{};
  Reader reader(out);
  if (!reader.run(root)) {
    error = reader.error();
    return false;
  }
  return true;
}

}  // namespace vecto_runtime::tools
