// Record validation rules (runtime/spec/format.md, section "Validation").

#include "validate.hpp"

#include "constraint_validate.hpp"  // GAME-020
#include "controls_validate.hpp"    // GAME-022
#include "vecto_runtime/atlas_variants.hpp"  // GAME-044

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace vecto_runtime {

namespace {

bool same_bits(float a, float b) noexcept {
  return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool within(float value, float minimum, float maximum) noexcept {
  return std::isfinite(value) && value >= minimum && value <= maximum;
}

class Validator final {
 public:
  Validator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return info() && nodes() && slots() && pages() && regions() && attachments() && events() &&
           actions() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  std::string label(std::string_view kind, std::uint32_t index, std::uint32_t name) const {
    std::string text = std::string(kind) + " " + std::to_string(index);
    if (name < character_.string_count()) {
      text += " '" + std::string(character_.string(name)) + "'";
    }
    return text;
  }

  bool text(const std::string& where, std::string_view field, std::uint32_t index, bool non_empty) {
    if (index >= character_.string_count()) {
      return fail(where + ": " + std::string(field) + " is not a valid string index");
    }
    if (non_empty && character_.string(index).empty()) {
      return fail(where + ": " + std::string(field) + " must not be empty");
    }
    return true;
  }

  bool finite(const std::string& where, std::string_view field, float value) {
    if (!std::isfinite(value)) {
      return fail(where + ": " + std::string(field) + " is not a finite number");
    }
    return true;
  }

  bool range(const std::string& where, std::string_view field, float value, float minimum,
             float maximum) {
    if (!within(value, minimum, maximum)) {
      return fail(where + ": " + std::string(field) + " is outside [" + std::to_string(minimum) + ", " +
                  std::to_string(maximum) + "]");
    }
    return true;
  }

  bool color(const std::string& where, float r, float g, float b, float a) {
    return range(where, "color_r", r, 0, 1) && range(where, "color_g", g, 0, 1) &&
           range(where, "color_b", b, 0, 1) && range(where, "color_a", a, 0, 1);
  }

  // Ids and names must be unique within one kind of element.
  bool unique(std::string_view kind, std::vector<std::string_view>& values, std::string_view field) {
    std::sort(values.begin(), values.end());
    const auto duplicate = std::adjacent_find(values.begin(), values.end());
    if (duplicate != values.end()) {
      return fail("two " + std::string(kind) + " elements share the " + std::string(field) + " '" +
                  std::string(*duplicate) + "'");
    }
    values.clear();
    return true;
  }

  bool info() {
    const InfoRecord record = character_.info();
    const std::string where = "info";
    if (!text(where, "name", record.name, true) || !text(where, "exporter", record.exporter, false) ||
        !text(where, "exporter_version", record.exporter_version, false) ||
        !text(where, "source_hash", record.source_hash, false)) {
      return false;
    }
    if (!(std::isfinite(record.frame_rate) && record.frame_rate > 0)) {
      return fail("info: frame_rate must be a finite number above 0");
    }
    if (!finite(where, "bounds_x", record.bounds_x) || !finite(where, "bounds_y", record.bounds_y) ||
        !range(where, "bounds_width", record.bounds_width, 0, 3.0e38f) ||
        !range(where, "bounds_height", record.bounds_height, 0, 3.0e38f)) {
      return false;
    }
    if (record.alpha_mode > static_cast<std::uint32_t>(AlphaMode::straight)) {
      return fail("info: alpha_mode is not a known value");
    }
    // GAME-013: corrections and both are checked against CORR (corrections.cpp); Live Mesh keeps cutout.
    if (record.export_mode != static_cast<std::uint32_t>(ExportMode::cutout) &&
        record.export_mode != static_cast<std::uint32_t>(ExportMode::corrections) &&
        record.export_mode != static_cast<std::uint32_t>(ExportMode::both)) {
      return fail("info: export_mode must be cutout, corrections or both");
    }
    return true;
  }

  bool nodes() {
    const std::uint32_t count = character_.node_count();
    if (count == 0) {
      return fail("a character needs at least one node");
    }
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < count; ++index) {
      const NodeRecord node = character_.node(index);
      const std::string where = label("node", index, node.name);
      if (!text(where, "id", node.id, true) || !text(where, "name", node.name, true)) {
        return false;
      }
      ids.push_back(character_.string(node.id));
      names.push_back(character_.string(node.name));
      if (node.parent != kNone && node.parent >= index) {
        return fail(where + ": parent must be stored before the node");
      }
      if (node.kind > static_cast<std::uint32_t>(NodeKind::control)) {
        return fail(where + ": kind is not a known value");
      }
      if (!finite(where, "translate_x", node.translate_x) ||
          !finite(where, "translate_y", node.translate_y) || !finite(where, "rotate", node.rotate) ||
          !finite(where, "scale_x", node.scale_x) || !finite(where, "scale_y", node.scale_y)) {
        return false;
      }
      if (node.kind == static_cast<std::uint32_t>(NodeKind::bone)) {
        if (!bone(where, node)) {
          return false;
        }
      } else if (!non_bone(where, node)) {
        return false;
      }
    }
    return unique("node", ids, "id") && unique("node", names, "name");
  }

  bool bone(const std::string& where, const NodeRecord& node) {
    if (!range(where, "length", node.length, 0, 1.0e6f) ||
        !range(where, "stretch", node.stretch, 0.01f, 100) ||
        !range(where, "preserve_area", node.preserve_area, 0, 2) ||
        !range(where, "max_width_change", node.max_width_change, 0, 10) ||
        !range(where, "joint_sharpness", node.joint_sharpness, 0, 1) ||
        !range(where, "joint_bias", node.joint_bias, -1, 1) ||
        !range(where, "limit_min", node.limit_min, -360, 360) ||
        !range(where, "limit_max", node.limit_max, -360, 360) ||
        !range(where, "in_front", node.in_front, -100, 100)) {
      return false;
    }
    if (node.limit_min > node.limit_max) {
      return fail(where + ": limit_min is above limit_max");
    }
    if ((node.flags & ~kNodeFlagLimit) != 0) {
      return fail(where + ": flags hold unknown bits");
    }
    return true;
  }

  bool non_bone(const std::string& where, const NodeRecord& node) {
    const bool defaults = same_bits(node.length, bone_default::length) &&
                          same_bits(node.stretch, bone_default::stretch) &&
                          same_bits(node.preserve_area, bone_default::preserve_area) &&
                          same_bits(node.max_width_change, bone_default::max_width_change) &&
                          same_bits(node.joint_sharpness, bone_default::joint_sharpness) &&
                          same_bits(node.joint_bias, bone_default::joint_bias) &&
                          same_bits(node.limit_min, bone_default::limit_min) &&
                          same_bits(node.limit_max, bone_default::limit_max) &&
                          same_bits(node.in_front, bone_default::in_front) && node.flags == 0;
    if (!defaults) {
      return fail(where + ": a node that is not a bone must keep the bone fields at their defaults");
    }
    return true;
  }

  bool slots() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < character_.slot_count(); ++index) {
      const SlotRecord slot = character_.slot(index);
      const std::string where = label("slot", index, slot.name);
      if (!text(where, "id", slot.id, true) || !text(where, "name", slot.name, true)) {
        return false;
      }
      ids.push_back(character_.string(slot.id));
      names.push_back(character_.string(slot.name));
      if (slot.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (slot.attachment != kNone && slot.attachment >= character_.attachment_count()) {
        return fail(where + ": attachment is not a valid attachment index");
      }
      if (!color(where, slot.color_r, slot.color_g, slot.color_b, slot.color_a)) {
        return false;
      }
      if (slot.blend > static_cast<std::uint32_t>(BlendMode::screen)) {
        return fail(where + ": blend is not a known value");
      }
    }
    return unique("slot", ids, "id") && unique("slot", names, "name");
  }

  bool pages() {
    std::vector<std::string_view> paths;
    for (std::uint32_t index = 0; index < character_.page_count(); ++index) {
      const PageRecord page = character_.page(index);
      const std::string where = "page " + std::to_string(index);
      if (!text(where, "path", page.path, true)) {
        return false;
      }
      const std::string_view path = character_.string(page.path);
      if (path.front() == '/' || path.front() == '\\' || path.find(':') != std::string_view::npos) {
        return fail(where + ": path must be relative");
      }
      paths.push_back(path);
      if (page.width == 0 || page.height == 0) {
        return fail(where + ": width and height must be at least 1");
      }
      if (!(std::isfinite(page.scale) && page.scale > 0)) {
        return fail(where + ": scale must be a finite number above 0");
      }
      if (page.filter > static_cast<std::uint32_t>(TextureFilter::nearest)) {
        return fail(where + ": filter is not a known value");
      }
    }
    return unique("page", paths, "path");
  }

  bool regions() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < character_.region_count(); ++index) {
      const RegionRecord region = character_.region(index);
      const std::string where = label("region", index, region.name);
      if (!text(where, "id", region.id, true) || !text(where, "name", region.name, true)) {
        return false;
      }
      ids.push_back(character_.string(region.id));
      names.push_back(character_.string(region.name));
      if (region.page >= character_.page_count()) {
        return fail(where + ": page is not a valid page index");
      }
      if (region.width == 0 || region.height == 0) {
        return fail(where + ": width and height must be at least 1");
      }
      if (region.rotated > 1) {
        return fail(where + ": rotated must be 0 or 1");
      }
      const PageRecord page = character_.page(region.page);
      const std::uint64_t across = region.rotated != 0 ? region.height : region.width;
      const std::uint64_t down = region.rotated != 0 ? region.width : region.height;
      if (region.x + across > page.width || region.y + down > page.height) {
        return fail(where + ": rectangle lies outside its page");
      }
      if (static_cast<std::uint64_t>(region.offset_x) + region.width > region.original_width ||
          static_cast<std::uint64_t>(region.offset_y) + region.height > region.original_height) {
        return fail(where + ": trimmed rectangle lies outside the original size");
      }
      if (!finite(where, "pivot_x", region.pivot_x) || !finite(where, "pivot_y", region.pivot_y)) {
        return false;
      }
    }
    return unique("region", ids, "id") && unique("region", names, "name");
  }

  bool attachments() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    std::uint32_t region_records = 0;
    for (std::uint32_t index = 0; index < character_.attachment_count(); ++index) {
      const AttachmentRecord attachment = character_.attachment(index);
      const std::string where = label("attachment", index, attachment.name);
      if (!text(where, "id", attachment.id, true) || !text(where, "name", attachment.name, true)) {
        return false;
      }
      ids.push_back(character_.string(attachment.id));
      names.push_back(character_.string(attachment.name));
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
        continue;  // GAME-010: checked by validate_meshes (mesh_validate.cpp)
      }
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        continue;  // GAME-033: checked by validate_sequences (sequence_attachment.cpp)
      }
      if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::path)) {
        continue;  // GAME-022: checked by validate_controls (controls_validate.cpp)
      }
      if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::region)) {
        const auto name = attachment_kind_name(static_cast<AttachmentKind>(attachment.kind));
        return fail(where + ": kind " + (name.empty() ? std::to_string(attachment.kind) : std::string(name)) +
                    " is not supported by format 0.1");
      }
      if (attachment.data != region_records || region_records >= character_.region_attachment_count()) {
        return fail(where + ": data must be the next unused region attachment record");
      }
      const RegionAttachmentRecord region = character_.region_attachment(region_records);
      ++region_records;
      if (region.region >= character_.region_count()) {
        return fail(where + ": region is not a valid region index");
      }
      if (!finite(where, "x", region.x) || !finite(where, "y", region.y) ||
          !finite(where, "rotate", region.rotate) || !finite(where, "scale_x", region.scale_x) ||
          !finite(where, "scale_y", region.scale_y) ||
          !color(where, region.color_r, region.color_g, region.color_b, region.color_a)) {
        return false;
      }
    }
    if (region_records != character_.region_attachment_count()) {
      return fail("ATCH holds region attachment records that no attachment uses");
    }
    return unique("attachment", ids, "id") && unique("attachment", names, "name");
  }

  bool events() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < character_.event_count(); ++index) {
      const EventRecord event = character_.event(index);
      const std::string where = label("event", index, event.name);
      if (!text(where, "id", event.id, true) || !text(where, "name", event.name, true) ||
          !finite(where, "number", event.number) || !text(where, "text", event.text, false)) {
        return false;
      }
      ids.push_back(character_.string(event.id));
      names.push_back(character_.string(event.name));
    }
    return unique("event", ids, "id") && unique("event", names, "name");
  }

  bool key_value(const std::string& where, Channel channel, float value) {
    switch (channel) {
      case Channel::stretch:
        return range(where, "value", value, 0.01f, 100);
      case Channel::in_front:
        return range(where, "value", value, -100, 100);
      case Channel::color_r:
      case Channel::color_g:
      case Channel::color_b:
      case Channel::color_a:
        return range(where, "value", value, 0, 1);
      case Channel::visible:
        if (!same_bits(value, 0.0f) && !same_bits(value, 1.0f)) {
          return fail(where + ": visible keys hold 0 or 1");
        }
        return true;
      case Channel::attachment: {
        const auto limit = static_cast<float>(character_.attachment_count());
        if (!std::isfinite(value) || value != std::floor(value) || value < -1 || value >= limit ||
            same_bits(value, -0.0f)) {
          return fail(where + ": attachment keys hold an attachment index or -1");
        }
        return true;
      }
      default:
        return finite(where, "value", value);
    }
  }

  // GAME-061: exactly the checks track() makes on one key, without building messages: true
  // when every one of them passes.
  bool key_passes(const KeyRecord& key, std::uint32_t key_index, float previous, Channel channel,
                  float duration) const noexcept {
    if (!within(key.frame, 0, duration) || (key_index > 0 && !(key.frame > previous))) {
      return false;
    }
    const float value = key.value;
    switch (channel) {
      case Channel::stretch:
        if (!within(value, 0.01f, 100)) return false;
        break;
      case Channel::in_front:
        if (!within(value, -100, 100)) return false;
        break;
      case Channel::color_r:
      case Channel::color_g:
      case Channel::color_b:
      case Channel::color_a:
        if (!within(value, 0, 1)) return false;
        break;
      case Channel::visible:
        if (!same_bits(value, 0.0f) && !same_bits(value, 1.0f)) return false;
        break;
      case Channel::attachment: {
        const auto limit = static_cast<float>(character_.attachment_count());
        if (!std::isfinite(value) || value != std::floor(value) || value < -1 || value >= limit ||
            same_bits(value, -0.0f)) {
          return false;
        }
        break;
      }
      default:
        if (!std::isfinite(value)) return false;
        break;
    }
    if (key.interpolation > static_cast<std::uint32_t>(Interpolation::bezier) ||
        (is_step_channel(channel) && key.interpolation != static_cast<std::uint32_t>(Interpolation::step))) {
      return false;
    }
    if (key.interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
      return within(key.curve_x1, 0, 1) && within(key.curve_x2, 0, 1) && std::isfinite(key.curve_y1) &&
             std::isfinite(key.curve_y2);
    }
    return same_bits(key.curve_x1, 0) && same_bits(key.curve_y1, 0) && same_bits(key.curve_x2, 0) &&
           same_bits(key.curve_y2, 0);
  }

  bool track(const std::string& action_where, const ActionRecord& action, std::uint32_t index,
             std::uint32_t& next_key) {
    const TrackRecord record = character_.track(index);
    // GAME-061: the location text is built only for a message (loading a valid file builds none).
    const auto where = [&] { return action_where + " track " + std::to_string(index - action.first_track); };
    const auto channel = static_cast<Channel>(record.channel);
    if (record.target_kind == static_cast<std::uint32_t>(TargetKind::node)) {
      if (record.target >= character_.node_count()) {
        return fail(where() + ": target is not a valid node index");
      }
      if (!is_node_channel(channel)) {
        return fail(where() + ": channel is not a node channel");
      }
      const bool is_bone =
          character_.node(record.target).kind == static_cast<std::uint32_t>(NodeKind::bone);
      if (!is_bone && (channel == Channel::stretch || channel == Channel::in_front)) {
        return fail(where() + ": stretch and in_front tracks need a bone");
      }
    } else if (record.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      if (record.target >= character_.slot_count()) {
        return fail(where() + ": target is not a valid slot index");
      }
      if (!is_slot_channel(channel)) {
        return fail(where() + ": channel is not a slot channel");
      }
    } else if (record.target_kind == kConstraintTargetKind) {
      // GAME-020: a constraint's strength track (constraint_validate.cpp).
      if (!valid_constraint_track(character_, record)) {
        return fail(where() + ": a constraint track names a constraint and the strength channel");
      }
    } else if (record.target_kind == kControlTargetKind || record.target_kind == kPoseTargetKind) {
      // GAME-022: a control's value or a pose's weight (controls_validate.cpp).
      if (!valid_control_track(character_, record)) {
        return fail(where() + ": a control track names a control and a value channel, a pose track a pose and weight");
      }
    } else if (record.target_kind == kSkinTargetKind) {
      // GAME-032: an Active Skin track (skins.cpp checks its values).
      if (record.target != 0 || record.channel != kSkinChannelActive) {
        return fail(where() + ": a skin track has target 0 and the active_skin channel");
      }
    } else {
      return fail(where() + ": target_kind is not a known value");
    }
    if (record.first_key != next_key || record.key_count == 0 ||
        static_cast<std::uint64_t>(record.first_key) + record.key_count > character_.key_count()) {
      return fail(where() + ": keys must be the next one or more unused key records");
    }
    next_key += record.key_count;
    float previous = 0;
    for (std::uint32_t key_index = 0; key_index < record.key_count; ++key_index) {
      const KeyRecord key = character_.key(record.first_key + key_index);
      // GAME-061: a key that passes every check below needs no location text.
      if (key_passes(key, key_index, previous, channel, action.duration)) {
        previous = key.frame;
        continue;
      }
      const std::string key_where = where() + " key " + std::to_string(key_index);
      if (!range(key_where, "frame", key.frame, 0, action.duration)) {
        return false;
      }
      if (key_index > 0 && !(key.frame > previous)) {
        return fail(key_where + ": frames must increase strictly");
      }
      previous = key.frame;
      if (!key_value(key_where, channel, key.value)) {
        return false;
      }
      if (key.interpolation > static_cast<std::uint32_t>(Interpolation::bezier)) {
        return fail(key_where + ": interpolation is not a known value");
      }
      if (is_step_channel(channel) && key.interpolation != static_cast<std::uint32_t>(Interpolation::step)) {
        return fail(key_where + ": attachment and visible keys must use step interpolation");
      }
      if (key.interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
        if (!range(key_where, "curve_x1", key.curve_x1, 0, 1) ||
            !range(key_where, "curve_x2", key.curve_x2, 0, 1) ||
            !finite(key_where, "curve_y1", key.curve_y1) || !finite(key_where, "curve_y2", key.curve_y2)) {
          return false;
        }
      } else if (!same_bits(key.curve_x1, 0) || !same_bits(key.curve_y1, 0) ||
                 !same_bits(key.curve_x2, 0) || !same_bits(key.curve_y2, 0)) {
        return fail(key_where + ": curve fields must be 0 unless the key is bezier");
      }
    }
    return true;
  }

  bool actions() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    std::vector<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> channels;
    std::uint32_t next_track = 0;
    std::uint32_t next_key = 0;
    std::uint32_t next_event_key = 0;
    for (std::uint32_t index = 0; index < character_.action_count(); ++index) {
      const ActionRecord action = character_.action(index);
      const std::string where = label("action", index, action.name);
      if (!text(where, "id", action.id, true) || !text(where, "name", action.name, true)) {
        return false;
      }
      ids.push_back(character_.string(action.id));
      names.push_back(character_.string(action.name));
      if (!(std::isfinite(action.frame_rate) && action.frame_rate > 0)) {
        return fail(where + ": frame_rate must be a finite number above 0");
      }
      if (!range(where, "duration", action.duration, 0, 3.0e38f)) {
        return false;
      }
      if (action.loop > 1) {
        return fail(where + ": loop must be 0 or 1");
      }
      if (action.root_motion_node != kNone && action.root_motion_node >= character_.node_count()) {
        return fail(where + ": root_motion_node is not a valid node index");
      }
      if (action.first_track != next_track ||
          static_cast<std::uint64_t>(action.first_track) + action.track_count > character_.track_count()) {
        return fail(where + ": tracks must be the next unused track records");
      }
      next_track += action.track_count;
      channels.clear();
      for (std::uint32_t track_index = action.first_track; track_index < next_track; ++track_index) {
        if (!track(where, action, track_index, next_key)) {
          return false;
        }
        const TrackRecord record = character_.track(track_index);
        channels.emplace_back(record.target_kind, record.target, record.channel);
      }
      std::sort(channels.begin(), channels.end());
      if (std::adjacent_find(channels.begin(), channels.end()) != channels.end()) {
        return fail(where + ": two tracks animate the same channel of the same target");
      }
      if (action.first_event_key != next_event_key ||
          static_cast<std::uint64_t>(action.first_event_key) + action.event_key_count >
              character_.event_key_count()) {
        return fail(where + ": event keys must be the next unused event key records");
      }
      next_event_key += action.event_key_count;
      if (!event_keys(where, action)) {
        return false;
      }
    }
    if (next_track != character_.track_count() || next_key != character_.key_count() ||
        next_event_key != character_.event_key_count()) {
      return fail("ACTN holds track, key or event key records that no action uses");
    }
    return unique("action", ids, "id") && unique("action", names, "name");
  }

  bool event_keys(const std::string& action_where, const ActionRecord& action) {
    float previous = 0;
    for (std::uint32_t index = 0; index < action.event_key_count; ++index) {
      const EventKeyRecord key = character_.event_key(action.first_event_key + index);
      const std::string where = action_where + " event key " + std::to_string(index);
      if (!range(where, "frame", key.frame, 0, action.duration)) {
        return false;
      }
      if (index > 0 && key.frame < previous) {
        return fail(where + ": event key frames must not decrease");
      }
      previous = key.frame;
      if (key.event >= character_.event_count()) {
        return fail(where + ": event is not a valid event index");
      }
      if ((key.flags & ~(kEventKeyInteger | kEventKeyNumber | kEventKeyText)) != 0) {
        return fail(where + ": flags hold unknown bits");
      }
      if ((key.flags & kEventKeyInteger) == 0 && key.integer != 0) {
        return fail(where + ": integer must be 0 unless overridden");
      }
      if ((key.flags & kEventKeyNumber) != 0 ? !std::isfinite(key.number) : !same_bits(key.number, 0)) {
        return fail(where + ": number must be finite when overridden and 0 otherwise");
      }
      if ((key.flags & kEventKeyText) != 0) {
        if (!text(where, "text", key.text, false)) {
          return false;
        }
      } else if (key.text != kNone) {
        return fail(where + ": text must be none unless overridden");
      }
    }
    return true;
  }

  // Every feature the content uses must be declared in required_features.
  bool features() {
    std::uint64_t used = 0;
    if (character_.region_attachment_count() > 0) {
      used |= feature::region_attachments;
    }
    for (std::uint32_t index = 0; index < character_.key_count(); ++index) {
      if (character_.key(index).interpolation == static_cast<std::uint32_t>(Interpolation::bezier)) {
        used |= feature::bezier_keys;
        break;
      }
    }
    for (std::uint32_t index = 0; index < character_.track_count(); ++index) {
      if (character_.track(index).target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
        used |= feature::slot_tracks;
        break;
      }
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

bool validate_character(const Character& character, LoadStatus& status) {
  return Validator(character, status).run() &&
         validate_meshes(character, status) &&  // GAME-010: MESH and WGHT
         validate_solve(character, status) &&    // GAME-011: SOLV
         validate_sequences(character, status) &&  // GAME-033: SEQN
         validate_corrections(character, status) &&  // GAME-013: CORR
         validate_curve_follow(character, status) &&  // GAME-014: CFOL
         validate_atlas_variants(character, status) &&  // GAME-044: atlas Sizes
         validate_skins(character, status) &&  // GAME-032: SKNS
         validate_draw_order(character, status);  // GAME-035: DORD
}

}  // namespace vecto_runtime
