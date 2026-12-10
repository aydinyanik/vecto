// Link to Track commands (TRACK-001 P3b; docs/features/motion-tracking.md 4.6, 6.3-6.5).
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/track_link.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// What the driven properties show at `frame`: graph writes over the sampled animation.
struct Shown final {
  Document sampled;
  GraphEvaluation graphs;
};
Shown shown_at(const Document& document, double frame) {
  auto sampled = document;
  apply_animation_samples(sampled, sample_animation_frame(document, frame), document.mutation_revision(), {});
  auto graphs = evaluate_node_graphs(sampled, frame, &document);
  return {std::move(sampled), std::move(graphs)};
}
std::optional<double> shown_component(const Shown& shown, const Uuid& owner, std::string_view property) {
  const auto sample_owner = graph_property_owner(shown.sampled, owner, property);
  for (const auto& write : shown.graphs.writes)
    if (write.owner == sample_owner && write.property == property)
      if (const auto* number = std::get_if<double>(&write.value)) return *number;
  const auto base = graph_property_base(shown.sampled, owner, property);
  const auto* number = base ? std::get_if<double>(&*base) : nullptr;
  return number ? std::optional{*number} : std::nullopt;
}
// The target's shown value (a Number target has y = 0).
std::optional<Point> shown_value(const Shown& shown, const Uuid& owner, const GraphWriteProperty& target) {
  if (!track_link_vector(target)) {
    const auto x = shown_component(shown, owner, target.id);
    return x ? std::optional{Point{*x, 0}} : std::nullopt;
  }
  const auto x = shown_component(shown, owner, graph_property_first(target));
  const auto y = shown_component(shown, owner, target.second);
  return x && y ? std::optional{Point{*x, *y}} : std::nullopt;
}
// The value a node output carried in this evaluation.
const GraphValue* evaluated(const Shown& shown, const NodeGraphRef& ref, const Uuid& node, std::string_view socket) {
  for (const auto& item : shown.graphs.order)
    if (item.graph.owner == ref.owner && item.graph.tag == ref.tag && item.node == node && item.socket == socket && item.value)
      return &*item.value;
  return nullptr;
}
std::optional<Point> as_point(const GraphValue* value) {
  if (!value) return std::nullopt;
  if (const auto* p = std::get_if<Point>(value)) return *p;
  if (const auto* n = std::get_if<double>(value)) return Point{*n, 0};
  return std::nullopt;
}
// The group input sources (Track, Value) of a built link and the group's Strength now.
struct Inputs final {
  std::optional<Point> track, incoming;
  std::optional<bool> valid;
  double strength{1};
};
Inputs link_inputs(const Shown& shown, const NodeGraphRef& ref, const PropertyLink& link) {
  Inputs result;
  const auto* tag = node_graph(shown.sampled, ref);
  const auto* group = tag ? graph_node(*tag, link.mix) : nullptr;
  if (!group) return result;
  const auto* definition = shown.sampled.find_node_group(group->group_definition);
  if (!definition) return result;
  const auto source = [&](std::string_view name) -> const GraphValue* {
    const auto at = std::ranges::find(definition->group_inputs, name, &GraphSocketDefinition::name);
    const auto port = static_cast<std::size_t>(at - definition->group_inputs.begin());
    if (at == definition->group_inputs.end() || !graph_input(*group, port)) return nullptr;
    return evaluated(shown, ref, *graph_input(*group, port), graph_input_output(*group, port));
  };
  result.track = as_point(source("Track"));
  result.incoming = as_point(source("Value"));
  if (const auto* valid = evaluated(shown, ref, link.read, kTrackSampleValid))
    if (const auto* flag = std::get_if<bool>(valid)) result.valid = *flag;
  if (const auto address = track_link_strength_address(shown.sampled, ref, link))
    if (const auto value = animation_base_value(shown.sampled, address->owner, address->property))
      if (const auto* number = std::get_if<double>(&*value)) result.strength = *number;
  return result;
}
// Whether the link's Track Sample converts into its space on this frame. On a conversion domain
// miss (the footage size not known yet, a singular placement) its Position is a placeholder that a
// capture must not absorb.
bool converts(const Shown& shown, const Document& authored, const NodeGraphRef& ref, const PropertyLink& link, double frame) {
  const auto* tag = node_graph(shown.sampled, ref);
  const auto* node = tag ? graph_node(*tag, link.read) : nullptr;
  if (!node) return false;
  GraphTrackSampler sampler(shown.sampled, frame, &authored, false);
  std::string error;
  const auto sample = sampler.sample(*node, ref.owner, node->boolean_values[0], error, nullptr, nullptr,
                                     graph_is_track_sample(node->kind) && node->boolean_values[1]);
  return sample && sample->converted;
}
}  // namespace

ActionResult TrackingCommands::link_to_track(const std::vector<AnimationPropertyAddress>& targets, std::vector<NodeGraphRef>* created) {
  auto candidate = editor_.session_.document;
  std::vector<NodeGraphRef> linked;
  for (const auto& target : targets) {
    if (candidate.effective_lock(target.owner, LockScope::full_branch)) continue;
    if (std::ranges::any_of(linked, [&](const NodeGraphRef& ref) {
          const auto* tag = node_graph(candidate, ref);
          const auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
          return ref.owner == target.owner && link && link->target == target.property;
        }))
      continue;
    auto tag = make_track_link(candidate, target.owner, target.property);
    if (!tag) continue;
    const auto id = tag->id;
    auto graphs = candidate.object_of(target.owner)->node_graphs;
    graphs.push_back(std::move(*tag));
    if (!candidate.replace_node_graphs(target.owner, std::move(graphs))) return {false, "Cannot link a property on a locked object"};
    linked.push_back({target.owner, id});
  }
  if (linked.empty()) return {false, "This property cannot follow a track"};
  auto result = editor_.structural_action("Link to Track", [&] { editor_.session_.document = std::move(candidate); return true; });
  if (result.ok && created) *created = std::move(linked);
  return result;
}

ActionResult TrackingCommands::rewire_track_links(const std::vector<NodeGraphRef>& links, const std::string& label,
                                                  const std::function<bool(const Document&, const Uuid&, PropertyLink&)>& edit) {
  const auto frame = editor_.timeline_.current_frame;
  const auto& document = editor_.session_.document;
  const auto before = shown_at(document, frame);
  auto candidate = document;
  struct Rewired final { NodeGraphRef ref; PropertyLink link; GraphWriteProperty target; std::optional<Point> shown; };
  std::vector<Rewired> rewired;
  for (const auto& ref : links) {
    const auto* tag = node_graph(candidate, ref);
    auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
    if (!link || !link->track || !edit(candidate, ref.owner, *link)) continue;
    const auto target = track_link_target(candidate, ref.owner, link->target);
    if (!target) continue;
    auto next = *tag;
    if (!build_track_link(candidate, ref.owner, *link, next) || !candidate.replace_graph(ref, std::move(next)))
      return {false, "Cannot rewire this link (locked object or unavailable property)"};
    rewired.push_back({ref, *link, *target, shown_value(before, ref.owner, *target)});
  }
  if (rewired.empty()) return {true, {}};
  // Keep each driven property where it is: Offset = what it shows now minus what the track gives.
  const auto after = shown_at(candidate, frame);
  std::size_t lost{}, keyed{}, unconverted{};
  for (const auto& [ref, link, target, shown] : rewired) {
    if (!shown || !link.track || link.track->tracker.empty()) continue;
    const auto offsets = track_link_offset_addresses(candidate, ref, link);
    if (std::ranges::any_of(offsets, [&](const auto& address) { return candidate.find_container_animation_track(address.owner, address.property); })) {
      ++keyed;  // a keyed Offset already says where the property goes
      continue;
    }
    if (!converts(after, candidate, ref, link, frame)) {
      ++unconverted;
      continue;
    }
    const auto inputs = link_inputs(after, ref, link);
    if (!inputs.track || !inputs.incoming) continue;
    if (inputs.valid == std::optional{false}) ++lost;
    // Result = incoming + (effect - incoming) * Strength; effect = Track + Offset (+ incoming in Add).
    const double s = std::abs(inputs.strength) > 1e-9 ? inputs.strength : 1.0;
    const Point effect{inputs.incoming->x + (shown->x - inputs.incoming->x) / s, inputs.incoming->y + (shown->y - inputs.incoming->y) / s};
    Point offset{effect.x - inputs.track->x, effect.y - inputs.track->y};
    if (link.mode == PropertyLinkMode::add) { offset.x -= inputs.incoming->x; offset.y -= inputs.incoming->y; }
    if (!track_link_vector(target)) offset.y = 0;
    const auto* tag = node_graph(candidate, ref);
    if (!tag) continue;
    auto next = *tag;
    if (!set_track_link_offset(candidate, next, link, offset) || !candidate.replace_graph(ref, std::move(next)))
      return {false, "The offset exceeds the Offset range limit (±100000)"};
  }
  auto result = editor_.structural_action(label, [&] { editor_.session_.document = std::move(candidate); return true; });
  if (!result.ok) return result;
  if (unconverted) result.message = "The track cannot be placed on this frame yet (footage size unknown): the Offset was kept";
  else if (keyed) result.message = "Offset is keyed: not re-captured";
  else if (lost) result.message = "The track is lost here: the offset was captured from its nearest tracked frame";
  return result;
}

ActionResult TrackingCommands::set_link_track(const std::vector<NodeGraphRef>& links, TrackRef track) {
  // An empty reference clears the track: the property returns to its incoming value.
  if (!track.tracker.empty()) {
    const auto* tracker = editor_.session_.document.motion_tracking.find(track.tracker);
    if (!tracker) return {false, "Pick a track of a Motion Tracker"};
    if (track.track.empty() || !tracker->points.find(track.track)) return {false, "Click a marker to pick a track"};
  } else {
    track = {};
  }
  return rewire_track_links(links, track.tracker.empty() ? "Clear Link Track" : "Link to Track", [&](const Document&, const Uuid&, PropertyLink& link) {
    if (link.track == std::optional{track}) return false;
    link.track = track;
    return true;
  });
}

ActionResult TrackingCommands::set_track_link_output(const std::vector<NodeGraphRef>& links, TrackLinkOutput output) {
  return rewire_track_links(links, "Set Track Link Output", [&](const Document& document, const Uuid& owner, PropertyLink& link) {
    const auto target = track_link_target(document, owner, link.target);
    if (link.output == output || !target) return false;
    const auto outputs = track_link_outputs(*target);
    if (std::ranges::find(outputs, output) == outputs.end()) return false;
    link.output = output;
    return true;
  });
}

ActionResult TrackingCommands::set_track_link_space(const std::vector<NodeGraphRef>& links, TrackSampleSpace space) {
  const auto& document = editor_.session_.document;
  for (const auto& ref : links)
    if (const auto* tag = node_graph(document, ref))
      if (const auto link = property_link(document, ref.owner, *tag); link && link->track &&
          document.find_container_animation_track(ref.owner, graph_parameter_property(ref.tag, link->read, "mode")))
        return {false, "Space is animated in the node graph: edit its keys there"};
  return rewire_track_links(links, "Set Track Link Space", [&](const Document&, const Uuid&, PropertyLink& link) {
    if (link.space == space) return false;
    link.space = space;
    return true;
  });
}

ActionResult TrackingCommands::set_track_link_mode(const std::vector<NodeGraphRef>& links, PropertyLinkMode mode) {
  if (mode == PropertyLinkMode::multiply) return {false, "A track link replaces or adds to the property"};
  return rewire_track_links(links, "Set Track Link Mode", [&](const Document&, const Uuid&, PropertyLink& link) {
    if (link.mode == mode) return false;
    link.mode = mode;
    return true;
  });
}

ActionResult TrackingCommands::reset_track_link_offsets(const std::vector<NodeGraphRef>& links) {
  const auto& document = editor_.session_.document;
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& ref : links)
    if (const auto* tag = node_graph(document, ref))
      if (const auto link = property_link(document, ref.owner, *tag); link && link->track)
        for (auto& address : track_link_offset_addresses(document, ref, *link)) addresses.push_back(std::move(address));
  if (addresses.empty()) return {false, "No track link to reset"};
  return editor_.node_graphs.edit_graph_values(addresses, 0.0);
}

}  // namespace vecto::core
