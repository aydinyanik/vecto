// GAME-022: controls, pose sets and Link Property tags of a Game Character
// (include/vecto/application/game_character_controls.hpp). Controller Nulls become controls;
// Poses tags become pose sets in the order Vecto's pose blend runs them (rig_pose_layer.cpp:
// every stack of the document, tags top to bottom); a Link Property from a control's value to a
// pose weight is Live; other Link Property tags on rig properties are Baked per Action frame.
#include "vecto/application/game_character_controls.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/controls_format.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::application {
namespace {
using core::Document;
using core::Uuid;
using Status = GameCharacterStatus;
namespace runtime = vecto_runtime;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

std::string address_key(const Uuid& owner, std::string_view property) {
  return owner.text() + '\n' + std::string(property);
}

// The runtime channel a node property becomes, or empty (the planner's own mapping).
std::string_view node_channel(std::string_view property, bool bone) noexcept {
  if (property == core::kTransformPositionX) return "translate_x";
  if (property == core::kTransformPositionY) return "translate_y";
  if (property == core::kTransformRotation) return "rotate";
  if (property == core::kTransformScaleX) return "scale_x";
  if (property == core::kTransformScaleY) return "scale_y";
  if (bone && property == "bone.stretch") return "stretch";
  return {};
}

std::uint32_t channel_number(std::string_view channel) noexcept {
  constexpr std::string_view kNames[] = {"translate_x", "translate_y", "rotate", "scale_x", "scale_y", "stretch"};
  for (std::uint32_t index = 0; index < 6; ++index)
    if (kNames[index] == channel) return index;
  return 0;
}

std::optional<double> as_number(const std::optional<core::AnimationValue>& value) noexcept {
  if (!value) return std::nullopt;
  if (const auto* number = std::get_if<double>(&*value)) return *number;
  if (const auto* integer = std::get_if<std::int64_t>(&*value)) return static_cast<double>(*integer);
  if (const auto* boolean = std::get_if<bool>(&*value)) return *boolean ? 1.0 : 0.0;
  return std::nullopt;
}

const core::AnimationTrack* track_of(const core::AnimationSource& source, const Uuid& owner, std::string_view property) {
  for (const auto& track : source.tracks)
    if (track.enabled && track.owner == owner && track.property == property) return &track;
  return nullptr;
}

// A property's value at `frame` of an Action: its track there, else its authored value.
std::optional<double> value_at(const Document& doc, const core::AnimationSource* source, const Uuid& owner,
                               std::string_view property, double frame) {
  if (source)
    if (const auto* track = track_of(*source, owner, property)) return as_number(core::sample_track(*track, frame));
  return as_number(core::animation_base_value(doc, owner, property));
}

// The offset a translate channel's value moves by (the planner's convert_track rule).
double translate_offset(const Document& doc, const GameCharacterPlan& plan, std::size_t node, bool x) {
  const auto& planned = plan.nodes[node];
  const double moved = x ? planned.key_offset.x : planned.key_offset.y;
  if (planned.parent) return (x ? plan.nodes[*planned.parent].origin.x : plan.nodes[*planned.parent].origin.y) - moved;
  const auto* transform = doc.transform_of(planned.id);
  return transform ? (x ? transform->position.x : transform->position.y) : 0.0;
}

// The mapping of a Link Property's Curve Map and its whole-vector Offset.
struct LinkMap final {
  double in_min{0}, in_max{1}, out_min{0}, out_max{1};
  std::vector<core::SplineProfilePoint> profile;
  std::array<double, 2> offset{};
  core::PropertyLinkMode mode{core::PropertyLinkMode::replace};

  [[nodiscard]] std::optional<double> map(double value, bool second) const {
    if (in_min == in_max) return std::nullopt;
    const double t = std::clamp((value - in_min) / (in_max - in_min), 0., 1.);
    const auto y = profile.empty() ? std::optional{t} : core::evaluate_spline_profile(profile, t);
    if (!y) return std::nullopt;
    return out_min + *y * (out_max - out_min) + offset[second ? 1 : 0];
  }
  [[nodiscard]] double compose(double incoming, double mapped) const {
    if (mode == core::PropertyLinkMode::add) return incoming + mapped;
    if (mode == core::PropertyLinkMode::multiply) return incoming * mapped;
    return mapped;
  }
  // A straight curve: none, or the authored identity cubic from (0, v0) to (1, v1).
  [[nodiscard]] std::optional<std::array<double, 2>> straight() const {
    if (profile.empty()) return std::array<double, 2>{0, 1};
    if (profile.size() != 2 || profile[0].position != 0.0 || profile[1].position != 1.0) return std::nullopt;
    const double delta = profile[1].value - profile[0].value;
    if (profile[0].out_handle != core::Point{1.0 / 3.0, delta / 3.0} ||
        profile[1].in_handle != core::Point{-1.0 / 3.0, -delta / 3.0})
      return std::nullopt;
    return std::array<double, 2>{profile[0].value, profile[1].value};
  }
};

class ControlPlanner final {
 public:
  ControlPlanner(const Document& document, const std::set<std::string>& excluded, GameCharacterPlan& plan)
      : doc_(document), excluded_(excluded), plan_(plan) {}

  void run() {
    for (std::size_t index = 0; index < plan_.nodes.size(); ++index)
      if (plan_.nodes[index].kind != GameCharacterNodeKind::external_target) node_index_[plan_.nodes[index].id.text()] = index;
    for (std::size_t index = 0; index < plan_.parts.size(); ++index) part_index_[plan_.parts[index].id.text()] = index;
    controls();
    links();
    pose_sets();
    rest_of_baked_links();
  }

 private:
  struct Drive final {
    std::size_t control{};
    std::uint32_t axis{}, mode{};
    std::array<double, 6> mapping{};
  };
  struct Bake final {
    std::size_t baked{};  // index into plan.controls.baked
    LinkMap map;
    std::string source_property;  // the source component this channel reads
  };

  GameCharacterRow& row(const std::string& id, const Uuid& source, std::string name, std::string feature, Status status,
                        std::string reason) {
    GameCharacterRow value;
    value.id = id;
    value.source = source;
    value.name = std::move(name);
    value.feature = std::move(feature);
    value.status = status;
    value.reason = std::move(reason);
    value.excluded = excluded_.contains(value.id);
    plan_.rows.push_back(std::move(value));
    return plan_.rows.back();
  }

  std::optional<std::size_t> node_of(const Uuid& id) const {
    const auto found = node_index_.find(id.text());
    return found == node_index_.end() ? std::nullopt : std::optional{found->second};
  }

  bool inside(std::size_t node, std::size_t ancestor) const {
    for (std::optional<std::size_t> at = node; at; at = plan_.nodes[*at].parent)
      if (*at == ancestor) return true;
    return false;
  }

  // --- Controls -----------------------------------------------------------------------

  void controls() {
    std::unordered_set<std::string> names;
    for (const auto& node : plan_.nodes) {
      if (node.kind != GameCharacterNodeKind::group) continue;
      const auto* display = core::null_display_of(doc_, node.id);
      if (!display || !core::null_control_shape(display->shape)) continue;
      const bool region = display->shape == core::NullShape::region;
      std::string reason;
      if (!names.insert(node.name).second)
        reason = "Two controls are named " + in_quotes(node.name) + "; game code finds controls by name. Rename one.";
      auto& shown = row("control:" + node.id.text(), node.id, node.name, "Control",
                        reason.empty() ? Status::live : Status::refused, reason);
      if (!reason.empty() || shown.excluded) continue;
      GameCharacterControl control;
      control.id = node.id.text();
      control.name = node.name;
      control.node_id = node.id.text();
      control.region = region;
      control.value = {display->control_x, display->control_y};
      control.minimum = {display->minimum_x, display->minimum_y};
      control.maximum = {display->maximum_x, display->maximum_y};
      control.neutral = {display->neutral_x, display->neutral_y};
      control.step = display->step;
      control_index_[control.id] = plan_.controls.controls.size();
      plan_.controls.controls.push_back(std::move(control));
    }
  }

  // --- Link Property tags -------------------------------------------------------------

  // Every object of the character that carries graph tags: its nodes and parts.
  std::vector<Uuid> character_objects() const {
    std::vector<Uuid> objects;
    for (const auto& node : plan_.nodes)
      if (node.kind != GameCharacterNodeKind::external_target) objects.push_back(node.id);
    for (const auto& part : plan_.parts) objects.push_back(part.id);
    return objects;
  }

  // The Poses tag and pose a pose weight address names on `owner`.
  std::optional<std::pair<const core::ConstraintTag*, const core::RigPose*>> pose_of(const Uuid& owner,
                                                                                    std::string_view property) const {
    const auto tag_id = core::constraint_tag_of_address(property);
    const auto* stack = tag_id ? doc_.object_constraints.find(owner) : nullptr;
    if (!stack) return std::nullopt;
    for (const auto& tag : stack->tags) {
      if (tag.id != *tag_id || tag.kind != core::ObjectConstraintKind::poses) continue;
      for (const auto& pose : tag.poses.poses)
        if (core::rig_pose_weight_address(tag.id, pose.id) == property) return std::pair{&tag, &pose};
    }
    return std::nullopt;
  }

  void links() {
    const auto objects = character_objects();
    // Every property a link writes: a link reading one of them is a chain.
    std::unordered_set<std::string> written;
    for (const auto& owner : objects) {
      const auto* object = doc_.object_of(owner);
      if (!object) continue;
      for (const auto& tag : object->node_graphs) {
        if (!tag.enabled) continue;
        if (const auto link = core::property_link(doc_, owner, tag))
          for (const auto& channel : core::property_link_channels(doc_, owner, *link))
            written.insert(address_key(owner, channel.property));
      }
    }
    for (const auto& owner : objects) {
      const auto* object = doc_.object_of(owner);
      if (!object) continue;
      for (const auto& tag : object->node_graphs)
        if (tag.enabled) link(owner, tag, written);
    }
  }

  void link(const Uuid& owner, const core::NodeGraphTag& tag, const std::unordered_set<std::string>& written) {
    const std::string id = tag.id.text();
    const std::string name = tag.name.empty() ? std::string(doc_.name_of(owner)) : tag.name;
    auto link = core::property_link(doc_, owner, tag);
    if (!link) {
      const bool writes = std::ranges::any_of(tag.nodes, [](const core::PropertyGraphNode& node) {
        return node.kind == core::PropertyGraphNodeKind::write_property;
      });
      if (writes)
        row(id, owner, name, "Node graph", Status::refused,
            "This node graph writes properties of " + in_quotes(doc_.name_of(owner)) +
                ", which a game character cannot run. Only Link Property tags export (sampled per Action frame). "
                "Turn the graph off or rebuild it as a Link Property.");
      return;
    }
    if (link->track) {
      row(id, owner, name, "Link Property", Status::refused,
          "Link to Track reads tracking data, which exports in a later version. Turn this tag off or exclude it.");
      return;
    }
    if (!link->source || link->source_property.empty()) return;  // no source: it writes nothing
    const auto channels = core::property_link_channels(doc_, owner, *link);
    const auto* curve = core::graph_node(tag, link->curve);
    if (channels.empty() || !curve) return;
    LinkMap map;
    map.in_min = curve->input_values[1];
    map.in_max = curve->input_values[2];
    map.out_min = curve->input_values[3];
    map.out_max = curve->input_values[4];
    map.profile = curve->shape_profile;
    map.mode = link->mode;
    if (const auto* offset = link->offset.empty() ? nullptr : core::graph_node(tag, link->offset))
      map.offset = {offset->input_values[0], offset->input_values[1]};
    const auto source_component = [&](bool second) -> std::string {
      if (channels.size() < 2) return link->source_property;
      for (const auto& spec : core::graph_read_properties(doc_, *link->source))
        if (spec.id == link->source_property) return second ? spec.second : core::graph_property_first(spec);
      return link->source_property;
    };
    // Live: a control's value onto one pose weight through a straight Curve Map.
    const auto pose = channels.size() == 1 ? pose_of(owner, channels.front().property) : std::nullopt;
    const auto control = control_index_.find(link->source->text());
    const bool control_value = control != control_index_.end() &&
                               (link->source_property == core::kNullControlX || link->source_property == core::kNullControlY);
    const auto straight = map.straight();
    if (pose && control_value && straight && map.in_min != map.in_max) {
      const auto address = channels.front().property;
      if (drives_.contains(address_key(owner, address)) || baked_weights_.contains(address_key(owner, address))) {
        row(id, owner, name, "Link Property", Status::refused,
            "A second Link Property drives this pose weight; only one exports. Turn one off.");
        return;
      }
      Drive drive;
      drive.control = control->second;
      drive.axis = link->source_property == core::kNullControlY ? 1 : 0;
      drive.mode = static_cast<std::uint32_t>(link->mode);
      drive.mapping = {map.in_min, map.in_max, (*straight)[0], (*straight)[1], map.out_min, map.out_max};
      drives_[address_key(owner, address)] = drive;
      row(id, owner, name, "Link Property", Status::live,
          "The control " + in_quotes(plan_.controls.controls[control->second].name) +
              " sets this pose weight in the game (set_control).");
      return;
    }
    // Baked: the target becomes keys at every Action frame.
    std::string problem;
    if (written.contains(address_key(*link->source, source_component(false))) ||
        (channels.size() > 1 && written.contains(address_key(*link->source, source_component(true)))))
      problem = in_quotes(doc_.name_of(*link->source)) +
                " is itself driven by a Link Property. Chained links export in a later version.";
    std::vector<GameCharacterBakedLink> baked;
    for (const auto& channel : channels) {
      if (!problem.empty()) break;
      GameCharacterBakedLink entry;
      entry.owner = owner;
      entry.tag = tag.id;
      entry.target = channel.property;
      entry.second = channel.second;
      if (const auto weight = pose_of(owner, channel.property)) {
        entry.pose_id = weight->second->id.text();
        if (drives_.contains(address_key(owner, channel.property)) ||
            !baked_weights_.insert(address_key(owner, channel.property)).second)
          problem = "A second Link Property drives this pose weight; only one exports. Turn one off.";
      } else if (node_of(owner) && !node_channel(channel.property, true).empty()) {
        // Vecto's evaluated document keeps a node's own transform under a graph write, so the
        // conformance reference cannot check a sampled transform yet.
        problem = "It moves " + in_quotes(doc_.name_of(owner)) + " (" + channel.property +
                  "). A Link Property that moves a Bone or Group exports in a later version; key the channel "
                  "instead, or drive a pose weight.";
      } else {
        problem = "It drives " + in_quotes(channel.property) + " of " + in_quotes(doc_.name_of(owner)) +
                  ", which a game character does not export.";
      }
      if (!core::animatable_property_type(doc_, *link->source, source_component(channel.second)))
        problem = "Its source " + in_quotes(link->source_property) + " cannot be sampled.";
      baked.push_back(std::move(entry));
    }
    const std::string reason =
        problem.empty() ? std::string("Sampled at every Action frame; the game plays the sampled values") +
                              (control_value ? " and does not change them with set_control (only a straight "
                                               "Link Property onto a pose weight follows set_control)."
                                             : ".")
                        : problem;
    auto& shown = row(id, owner, name, "Link Property", problem.empty() ? Status::baked : Status::refused, reason);
    if (!problem.empty() || shown.excluded) return;
    for (std::size_t index = 0; index < baked.size(); ++index) {
      Bake bake;
      bake.baked = plan_.controls.baked.size();
      bake.map = map;
      bake.source_property = source_component(baked[index].second);
      bakes_.push_back(std::move(bake));
      links_.push_back(*link);
      plan_.controls.baked.push_back(std::move(baked[index]));
    }
  }

  // --- Pose sets ----------------------------------------------------------------------

  bool in_scope(const Uuid& root, const Uuid& id) const {
    std::size_t depth{};
    for (auto cursor = std::optional{id}; cursor && depth < 4096; cursor = doc_.parent_of(*cursor), ++depth)
      if (*cursor == root) return true;
    return false;
  }

  bool strength_fields(const core::ConstraintTag& tag, const Uuid& owner) const {
    const auto* layers = core::field_layers(doc_, owner);
    if (!layers || layers->empty()) return false;
    auto explicit_layers = *layers;
    for (auto& layer : explicit_layers) std::erase(layer.target_properties, std::string("*"));
    return !core::field_layers_for_target(explicit_layers, core::constraint_tag_address(tag.id, core::kConstraintStrength))
                .empty();
  }

  // The targets one pose value becomes (a Group's visibility hides every part under it).
  std::string targets_of(const core::RigPoseValue& value, std::vector<GameCharacterPoseTarget>& out) const {
    const auto owner_name = in_quotes(doc_.name_of(value.owner));
    if (value.property == core::kNodeVisibility) {
      std::vector<std::size_t> parts;
      if (const auto part = part_index_.find(value.owner.text()); part != part_index_.end()) {
        parts.push_back(part->second);
      } else if (const auto node = node_of(value.owner)) {
        for (std::size_t index = 0; index < plan_.parts.size(); ++index)
          if (inside(plan_.parts[index].node, *node)) parts.push_back(index);
      } else {
        return owner_name + " is not exported (hidden or left out), so a pose cannot show it. Include it.";
      }
      for (const auto part : parts)
        out.push_back({plan_.parts[part].id.text(), true, static_cast<std::uint32_t>(runtime::Channel::visible),
                       static_cast<std::uint32_t>(runtime::PoseBlend::step), 0});
      return {};
    }
    const auto node = node_of(value.owner);
    if (!node) {
      if (part_index_.contains(value.owner.text()))
        return "A pose moves the cutout " + owner_name + ". Only Bones and Groups move in a game character for now; "
               "put the cutout in a Group and pose the Group.";
      return owner_name + " is not exported (hidden or left out), so a pose cannot move it. Include it.";
    }
    const auto channel = node_channel(value.property, plan_.nodes[*node].kind == GameCharacterNodeKind::bone);
    if (channel.empty())
      return "A pose changes " + in_quotes(value.property) + " of " + owner_name +
             ", which a game character does not export yet. Remove it from the pose.";
    if (!plan_.nodes[*node].keys_exact)
      return owner_name + " has a rotation or scale offset from re-parenting, so its poses would play differently in "
             "a game. Reset its transform offset.";
    const auto number = channel_number(channel);
    const bool factor = number >= static_cast<std::uint32_t>(runtime::Channel::scale_x);
    out.push_back({plan_.nodes[*node].id.text(), false, number,
                   static_cast<std::uint32_t>(factor ? runtime::PoseBlend::multiply : runtime::PoseBlend::add), 0});
    return {};
  }

  // A pose value in the runtime's convention: translate moves by the node's offset;
  // visibility is 1 unless Off.
  double runtime_value(const GameCharacterPoseTarget& target, const core::AnimationValue& value) const {
    if (target.slot) {
      const auto* integer = std::get_if<std::int64_t>(&value);
      return integer && *integer == static_cast<std::int64_t>(core::Visibility::off) ? 0.0 : 1.0;
    }
    const double number = as_number(value).value_or(0.0);
    if (target.channel > static_cast<std::uint32_t>(runtime::Channel::translate_y)) return number;
    const auto node = node_index_.at(target.target_id);
    return number - translate_offset(doc_, plan_, node, target.channel == 0);
  }

  void pose_sets() {
    for (const auto& stack : doc_.object_constraints.all()) {
      const auto owner_node = node_of(stack.owner);
      if (!owner_node) continue;  // cutouts are refused by the constraint compiler; outside is not ours
      for (const auto& tag : stack.tags)
        if (tag.kind == core::ObjectConstraintKind::poses && tag.enabled) pose_set(stack.owner, tag);
    }
  }

  void pose_set(const Uuid& owner, const core::ConstraintTag& tag) {
    const std::string name = tag.name.empty() ? std::string(doc_.name_of(owner)) : tag.name;
    std::string problem;
    if (strength_fields(tag, owner))
      problem = "Its Strength is driven by a Field, which exports in a later version. Key the Strength instead.";
    GameCharacterPoseSet set;
    set.id = tag.id.text();
    set.name = name;
    set.strength = std::clamp(tag.strength, 0.0, 1.0);
    std::unordered_map<std::string, std::size_t> target_index;  // "<target id>\n<channel>"
    for (const auto& rig_pose : tag.poses.poses) {
      GameCharacterPose pose;
      pose.id = rig_pose.id.text();
      pose.name = rig_pose.name;
      pose.weight = std::clamp(rig_pose.weight, 0.0, 1.0);
      const auto address = address_key(owner, core::rig_pose_weight_address(tag.id, rig_pose.id));
      if (const auto drive = drives_.find(address); drive != drives_.end()) {
        pose.control = drive->second.control;
        pose.axis = drive->second.axis;
        pose.mode = drive->second.mode;
        pose.mapping = drive->second.mapping;
      }
      for (const auto& value : rig_pose.values) {
        if (!problem.empty()) break;
        if (!in_scope(owner, value.owner)) continue;  // dormant in Vecto too
        const auto neutral = std::ranges::find_if(tag.poses.neutral, [&](const core::RigPoseValue& entry) {
          return entry.owner == value.owner && entry.property == value.property;
        });
        if (neutral == tag.poses.neutral.end()) continue;  // Vecto blends only Neutral's addresses
        std::vector<GameCharacterPoseTarget> targets;
        problem = targets_of(value, targets);
        for (auto& target : targets) {
          const auto key = target.target_id + '\n' + std::to_string(target.channel);
          auto found = target_index.find(key);
          if (found == target_index.end()) {
            target.neutral = runtime_value(target, neutral->value);
            found = target_index.emplace(key, set.targets.size()).first;
            set.targets.push_back(target);
          } else if (std::ranges::any_of(pose.values, [&](const auto& entry) { return entry.first == found->second; })) {
            problem = "Pose " + in_quotes(rig_pose.name) + " shows or hides a cutout twice (its own visibility and a "
                      "Group's). Keep one of them in the pose.";
            break;
          }
          pose.values.emplace_back(found->second, runtime_value(set.targets[found->second], value.value));
        }
      }
      set.poses.push_back(std::move(pose));
    }
    if (problem.empty() && set.poses.empty()) return;
    auto& shown = row(tag.id.text(), owner, name, "Constraint", problem.empty() ? Status::live : Status::refused, problem);
    if (!problem.empty() || shown.excluded) return;
    plan_.controls.pose_sets.push_back(std::move(set));
  }

  // --- Rest values of Baked links ------------------------------------------------------

  void rest_of_baked_links() {
    for (std::size_t index = 0; index < bakes_.size(); ++index) {
      const auto& bake = bakes_[index];
      const auto& baked = plan_.controls.baked[bake.baked];
      const auto& link = links_[index];
      const auto source = value_at(doc_, nullptr, *link.source, bake.source_property, 0);
      const auto incoming = value_at(doc_, nullptr, baked.owner, baked.target, 0);
      const auto mapped = source ? bake.map.map(*source, baked.second) : std::nullopt;
      if (!mapped || !incoming) continue;
      // The rest weight is the link's value at rest.
      const double driven = bake.map.compose(*incoming, *mapped);
      for (auto& set : plan_.controls.pose_sets)
        for (auto& pose : set.poses)
          if (pose.id == baked.pose_id) pose.weight = std::clamp(driven, 0.0, 1.0);
    }
  }

  const Document& doc_;
  const std::set<std::string>& excluded_;
  GameCharacterPlan& plan_;
  std::unordered_map<std::string, std::size_t> node_index_, part_index_, control_index_;
  std::unordered_map<std::string, Drive> drives_;
  std::unordered_set<std::string> baked_weights_;
  std::vector<Bake> bakes_;
  std::vector<core::PropertyLink> links_;  // per bake
};

// --- Tracks -----------------------------------------------------------------------------

// Keys of a control, pose or progress track at action-local frames: Vecto's linear and step
// keys as they are, anything else sampled at every frame.
std::vector<GameCharacterControlKey> control_keys(const core::AnimationTrack& track, const core::AnimationSource& source,
                                                  bool weight, bool& sampled) {
  const double start = source.range_start;
  const double end = std::max(start, source.range_end);
  auto keys = track.keys;
  std::ranges::sort(keys, {}, &core::AnimationKey::frame);
  const auto clamp = [&](double value) { return weight ? std::clamp(value, 0.0, 1.0) : value; };
  bool exact = !keys.empty() && track.settings == core::AnimationTrackSettings{} && keys.front().frame >= start - 1e-9 &&
               keys.back().frame <= end + 1e-9;
  for (std::size_t index = 0; exact && index + 1 < keys.size(); ++index) {
    const auto& key = keys[index];
    exact = !key.procedure && !key.departure_procedure && !keys[index + 1].procedure &&
            (key.interpolation == core::AnimationInterpolation::linear ||
             key.interpolation == core::AnimationInterpolation::step);
  }
  std::vector<GameCharacterControlKey> out;
  if (exact) {
    for (const auto& key : keys)
      if (const auto value = as_number(core::sample_track(track, key.frame)))
        out.push_back({key.frame - start, clamp(*value), key.interpolation == core::AnimationInterpolation::step});
    return out;
  }
  sampled = true;
  for (double frame = start;; frame = std::min(frame + 1, end)) {
    if (const auto value = as_number(core::sample_track(track, frame))) out.push_back({frame - start, clamp(*value), false});
    if (frame >= end) break;
  }
  return out;
}

std::vector<GameCharacterControlTrack>& tracks_of(GameCharacterPlan& plan, const core::AnimationSource& source) {
  return plan.controls.tracks[source.id.text()];
}

void put(std::vector<GameCharacterControlTrack>& tracks, GameCharacterControlTrack track) {
  std::erase_if(tracks, [&](const GameCharacterControlTrack& other) {
    return other.target_kind == track.target_kind && other.target_id == track.target_id && other.channel == track.channel;
  });
  tracks.push_back(std::move(track));
}

}  // namespace

bool game_character_hidden(const core::EvaluatedScene& scene, const Document& document, const Uuid& part) {
  for (const auto& item : scene.items.view())
    for (std::optional<Uuid> at = item.owner; at; at = document.parent_of(*at))
      if (*at == part) return false;
  return true;
}

void plan_game_character_controls(const Document& document, const Uuid& root, const std::set<std::string>& excluded,
                                  GameCharacterPlan& plan) {
  (void)root;  // the plan's nodes are the character
  ControlPlanner(document, excluded, plan).run();
}

std::optional<std::string> convert_game_character_control_track(const Document& document, GameCharacterPlan& plan,
                                                                 const core::AnimationTrack& track,
                                                                 const core::AnimationSource& source, bool& sampled) {
  (void)document;
  GameCharacterControlTrack out;
  bool weight = false;
  if (track.property == core::kNullControlX || track.property == core::kNullControlY) {
    const auto control = std::ranges::find(plan.controls.controls, track.owner.text(), &GameCharacterControl::id);
    if (control == plan.controls.controls.end()) return std::nullopt;
    out.target_kind = runtime::kControlTargetKind;
    out.target_id = control->id;
    out.channel = track.property == core::kNullControlY ? runtime::kControlChannelValueY : runtime::kControlChannelValueX;
  } else if (const auto tag = core::constraint_tag_of_address(track.property)) {
    const std::string tag_id = tag->text();
    const auto set = std::ranges::find(plan.controls.pose_sets, tag_id, &GameCharacterPoseSet::id);
    const auto entry = std::ranges::find(plan.constraints.program, tag_id, &GameCharacterConstraint::id);
    if (set != plan.controls.pose_sets.end()) {
      const GameCharacterPose* pose = nullptr;
      for (const auto& candidate : set->poses)
        if (core::rig_pose_weight_address(*tag, Uuid(candidate.id)) == track.property)
          pose = &candidate;
      if (!pose) return std::nullopt;
      out.target_kind = runtime::kPoseTargetKind;
      out.target_id = pose->id;
      out.channel = runtime::kPoseChannelWeight;
      weight = true;
    } else if (entry != plan.constraints.program.end() && entry->kind == runtime::kConstraintKindPathFollow &&
               track.property == core::constraint_tag_address(*tag, "path.progress")) {
      out.target_kind = runtime::kConstraintTargetKind;
      out.target_id = entry->id;
      out.channel = runtime::kConstraintChannelProgress;
    } else {
      return std::nullopt;
    }
  } else {
    return std::nullopt;
  }
  if (track.value_type != core::AnimationValueType::number || track.keys.empty())
    return in_quotes(track.property) + " has keys that are not numbers.";
  out.keys = control_keys(track, source, weight, sampled);
  if (out.keys.empty()) return in_quotes(track.property) + " has a key that is not a number.";
  put(tracks_of(plan, source), std::move(out));
  return std::string{};
}

std::string bake_game_character_links(const Document& document, GameCharacterPlan& plan,
                                      const core::AnimationSource& source, GameCharacterAction& action) {
  (void)action;  // Baked links write pose weights only (no node tracks yet)
  if (plan.controls.baked.empty()) return {};
  const double start = source.range_start;
  const double end = std::max(start, source.range_end);
  for (const auto& baked : plan.controls.baked) {
    const auto* object = document.object_of(baked.owner);
    const core::NodeGraphTag* tag = nullptr;
    if (object)
      for (const auto& candidate : object->node_graphs)
        if (candidate.id == baked.tag) tag = &candidate;
    const auto link = tag ? core::property_link(document, baked.owner, *tag) : std::nullopt;
    const auto* curve = link ? core::graph_node(*tag, link->curve) : nullptr;
    if (!curve || !link->source) return "A Link Property changed while exporting; export again.";
    LinkMap map;
    map.in_min = curve->input_values[1];
    map.in_max = curve->input_values[2];
    map.out_min = curve->input_values[3];
    map.out_max = curve->input_values[4];
    map.profile = curve->shape_profile;
    map.mode = link->mode;
    if (const auto* offset = link->offset.empty() ? nullptr : core::graph_node(*tag, link->offset))
      map.offset = {offset->input_values[0], offset->input_values[1]};
    std::string source_property = link->source_property;
    if (const auto channels = core::property_link_channels(document, baked.owner, *link); channels.size() > 1)
      for (const auto& spec : core::graph_read_properties(document, *link->source))
        if (spec.id == link->source_property) source_property = baked.second ? spec.second : core::graph_property_first(spec);
    std::vector<double> frames, values;
    for (double frame = start;; frame = std::min(frame + 1, end)) {
      const auto from = value_at(document, &source, *link->source, source_property, frame);
      const auto incoming = value_at(document, &source, baked.owner, baked.target, frame);
      const auto mapped = from ? map.map(*from, baked.second) : std::nullopt;
      if (!mapped || !incoming)
        return "The Link Property " + in_quotes(tag->name) + " cannot be sampled in this Action.";
      frames.push_back(frame - start);
      values.push_back(map.compose(*incoming, *mapped));
      if (frame >= end) break;
    }
    GameCharacterControlTrack track;
    track.target_kind = runtime::kPoseTargetKind;
    track.target_id = baked.pose_id;
    track.channel = runtime::kPoseChannelWeight;
    for (std::size_t index = 0; index < frames.size(); ++index)
      track.keys.push_back({frames[index], std::clamp(values[index], 0.0, 1.0), false});
    put(tracks_of(plan, source), std::move(track));
  }
  return {};
}

}  // namespace vecto::application
