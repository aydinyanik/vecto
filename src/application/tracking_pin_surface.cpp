// Pin to Surface and Snap to Surface (TRACK-002; docs/features/motion-tracking.md 4.8, 6.3, 6.6, 8.1).
#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "tracking_surface_capture.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// The style definition of the owner's own style stack holding `effect`.
std::optional<EffectSelection> effect_selection(const Document& doc, const Uuid& owner, const Uuid& effect) {
  const auto* appearance = doc.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  for (const auto& tag_id : appearance->style_tags)
    if (const auto* tag = doc.appearance.find_style_tag(tag_id))
      if (const auto* entries = doc.effects.effect_entries(tag->definition))
        if (std::ranges::any_of(*entries, [&](const EffectEntry& entry) { return entry.id == effect; }))
          return EffectSelection{tag->definition, effect};
  return std::nullopt;
}
// The owner's topmost top-level Corner Pin of a style it alone uses (a shared style would pin every
// object using it to this one surface).
std::optional<EffectSelection> own_corner_pin(const Document& doc, const Uuid& owner) {
  const auto* appearance = doc.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  std::optional<EffectSelection> found;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = doc.appearance.find_style_tag(tag_id);
    const auto* entries = tag ? doc.effects.effect_entries(tag->definition) : nullptr;
    if (!entries || doc.appearance.style_owner_count(tag->definition) != 1) continue;
    for (const auto& entry : *entries)
      if (entry.type == EffectType::corner_pin && !entry.group) found = EffectSelection{tag->definition, entry.id};
  }
  return found;
}
// The Corner Pin as the scene shows it (sampled, with graph writes). A drawable's pin works in
// its owner-local space; a group's pin filters its paint scope, whose coordinates are the
// artboard's (`scoped`).
struct ShownPin final {
  const EvaluatedEffect* effect{};
  bool scoped{};
};
ShownPin shown_pin(const EvaluatedScene& scene, const Uuid& effect) {
  const auto in = [&](const auto& styles) -> const EvaluatedEffect* {
    for (const auto& style : styles)
      for (const auto& fx : style.effects)
        if (fx.effect == effect && fx.type == EffectType::corner_pin) return &fx;
    return nullptr;
  };
  for (const auto& item : scene.items)
    if (const auto* found = in(item.style_program)) return {found, false};
  for (const auto& scope : scene.paint_scopes)
    if (const auto* found = in(scope.filters)) return {found, true};
  return {};
}
}  // namespace

bool TrackingCommands::pinnable(const Uuid& object) const {
  const auto& doc = editor_.session_.document;
  if (!doc.object_of(object) || doc.motion_tracking.find(object) || doc.effective_lock(object, LockScope::full_branch)) return false;
  // Only what can carry a Corner Pin (EffectFamily::add_effect's rule): drawn artwork, groups and
  // generators; never Mask objects (their FX process coverage) or non-visual objects (Nulls, Fields).
  if (doc.masks.find(object) || (!doc.appearance.appearance_of(object) && !doc.find_group(object) && !doc.find_generate_modifier(object)))
    return false;
  // Tracked footage is what the surface is measured on: it cannot be pinned to itself.
  return std::ranges::none_of(doc.motion_tracking.all(), [&](const auto& tracker) { return doc.motion_tracking.footage(tracker.owner) == object; });
}

bool TrackingCommands::has_surface_tracks() const {
  for (const auto& tracker : editor_.session_.document.motion_tracking.all())
    if (std::ranges::any_of(tracker.points, [](const PointTrackIntent& point) { return point.surface != nullptr; })) return true;
  return false;
}

ActionResult TrackingCommands::pin_to_surface(const std::vector<Uuid>& artworks, const TrackRef& surface) {
  const auto& document = editor_.session_.document;
  const double frame = editor_.timeline_.current_frame;
  const auto* tracker = document.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!track) return {false, "Pick a surface track"};
  if (!track->surface) return {false, "\"" + track->name + "\" is a point track: pick a surface track"};
  struct Pinned final {
    Uuid owner;
    EffectSelection pin;
    bool created{};
    std::optional<NodeGraphRef> previous;  // the artwork's earlier pin of this Corner Pin (replaced)
    Rect source;
    std::array<Point, 4> destination{};
    TrackSampleSpace space{TrackSampleSpace::destination_local};  // the pin's coordinate space
  };
  std::vector<Pinned> pinned;
  auto candidate = document;
  // A selected descendant of another selected artwork is warped by that artwork's pin already
  // (a group's Corner Pin filters its whole paint scope): only the topmost artwork is pinned.
  std::vector<Uuid> eligible;
  for (const auto& owner : artworks)
    if (pinnable(owner) && !tracking_carries(candidate, surface.tracker, owner)) eligible.push_back(owner);
  const auto roots = candidate.hierarchy_roots(eligible);
  const auto nested = std::ranges::count_if(eligible, [&](const Uuid& owner) { return std::ranges::find(roots, owner) == roots.end(); });
  for (const auto& owner : eligible) {
    if (std::ranges::any_of(pinned, [&](const Pinned& p) { return p.owner == owner; })) continue;
    if (std::ranges::find(roots, owner) == roots.end()) continue;
    Pinned entry{owner, {}, false, {}, {}, {}, TrackSampleSpace::destination_local};
    if (const auto existing = own_corner_pin(candidate, owner)) entry.pin = *existing;
    else {
      // A new Corner Pin at the end of the stack; zero offsets show the artwork unchanged.
      const auto effect = candidate.effects.add_effect(owner, EffectType::corner_pin);
      const auto selection = effect.empty() ? std::nullopt : effect_selection(candidate, owner, effect);
      if (!selection) continue;
      entry.pin = *selection; entry.created = true;
    }
    for (const auto& [ref, pin] : surface_pins(candidate, owner))
      if (pin.effect == entry.pin.effect) entry.previous = ref;
    // Re-pinning rebuilds the pin graph: keys on its placements or Hold would lose their nodes.
    if (entry.previous) {
      const auto prefix = std::string(kNodeGraphPrefix) + entry.previous->tag.text() + ".";
      if (std::ranges::any_of(candidate.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
            return track.owner == owner && track.property.starts_with(prefix);
          }))
        return {false, "The pin's placements or Hold are animated: edit their keys, or remove the Surface Pin graph first"};
    }
    pinned.push_back(entry);
  }
  if (pinned.empty()) return {false, "Select artwork to pin (not the footage or its Motion Tracker)"};
  // This frame's incoming rectangles and current placements (an existing pin keeps its look), on
  // each artwork's own artboard.
  for (std::size_t first = 0; first < pinned.size(); ++first) {
    const auto* board = candidate.owning_artboard(pinned[first].owner);
    if (std::ranges::any_of(pinned.begin(), pinned.begin() + std::ptrdiff_t(first), [&](const Pinned& earlier) {
          return candidate.owning_artboard(earlier.owner) == board;
        })) continue;
    RectangleEvaluator evaluator;
    const auto result = evaluator.evaluate_frame(candidate, frame, board ? std::optional{board->id} : std::nullopt);
    if (!result.scene) return {false, "The artwork could not be evaluated on this frame"};
    for (auto& entry : pinned) {
      if (candidate.owning_artboard(entry.owner) != board) continue;
      const auto source = corner_pin_source_in(*result.scene, entry.pin.effect);
      if (!source) return {false, "The artwork has no visible bounds to pin on this frame"};
      entry.source = *source;
      const auto shown = shown_pin(*result.scene, entry.pin.effect);
      entry.destination = entry.created || !shown.effect ? corner_pin_quad({}, *source) : corner_pin_quad(shown.effect->corner_pin, *source, 1.);
      entry.space = shown.scoped ? TrackSampleSpace::artboard : TrackSampleSpace::destination_local;
    }
  }
  // New pins: Destinations mode resting on the incoming corners (Reset gives the same values).
  for (const auto& entry : pinned)
    if (entry.created) {
      EffectProperties properties;
      auto& patch = properties.corner_pin.emplace();
      patch.coordinate_mode = CornerPinCoordinateMode::destinations;
      const auto values = corner_pin_coordinates_for(CornerPinCoordinateMode::destinations, entry.source, entry.destination);
      for (std::size_t i = 0; i < 8; ++i) patch.*corner_pin_patch_coordinates[i] = values[i];
      if (!candidate.effects.set_effect_properties({entry.pin}, properties)) return {false, "Cannot set up the Corner Pin"};
    }
  // The pin graphs with the surface's own corners first: this pass's conversion gives the quad the
  // placements are captured in (the artwork's local space, exactly as playback converts it).
  std::vector<NodeGraphRef> refs;
  for (const auto& entry : pinned) {
    auto tag = make_surface_pin(candidate, entry.owner, entry.pin.effect, surface, kSurfaceUnitCorners, entry.space);
    if (!tag) return {false, "Cannot build the Surface Pin graph"};
    // The capture pass reads a genuinely tracked sample (Hold off); the pin keeps Hold on.
    for (auto& node : tag->nodes) if (graph_is_surface_sample(node.kind)) node.boolean_values[0] = false;
    auto graphs = candidate.object_of(entry.owner)->node_graphs;
    if (entry.previous) {
      const auto at = std::ranges::find(graphs, entry.previous->tag, &NodeGraphTag::id);
      tag->id = entry.previous->tag;
      *at = std::move(*tag);
    } else {
      graphs.push_back(std::move(*tag));
    }
    refs.push_back({entry.owner, entry.previous ? entry.previous->tag : graphs.back().id});
    if (!candidate.replace_node_graphs(entry.owner, std::move(graphs))) return {false, "Cannot pin artwork on a locked object"};
  }
  std::vector<std::pair<NodeGraphRef, Uuid>> requests;
  std::vector<SurfacePin> pins;
  for (const auto& ref : refs) {
    const auto* tag = node_graph(candidate, ref);
    const auto pin = tag ? parse_surface_pin(*tag) : std::nullopt;
    if (!pin) return {false, "Cannot build the Surface Pin graph"};
    requests.emplace_back(ref, pin->sample);
    pins.push_back(*pin);
  }
  std::string problem;
  const auto captured = capture_surface_samples(candidate, frame, requests, surface, problem);
  if (!captured) return {false, problem};
  for (std::size_t i = 0; i < pinned.size(); ++i) {
    const auto& entry = pinned[i];
    const auto* tag = node_graph(candidate, refs[i]);
    const auto* pin = &pins[i];
    const auto& quad = (*captured)[i].quad;
    const auto& lens = (*captured)[i].lens;
    // Placements: the artwork's current corners in the surface's UV, so nothing moves now.
    auto next = *tag;
    graph_node(next, pin->sample)->boolean_values[0] = true;
    for (std::size_t c = 0; c < 4; ++c) {
      const auto uv = surface_uv(quad, entry.destination[c], lens);
      if (!uv || !std::isfinite(uv->x) || !std::isfinite(uv->y) || std::abs(uv->x) > 1000 || std::abs(uv->y) > 1000)
        return {false, "The artwork lies beyond the surface's horizon on this frame"};
      auto* node = graph_node(next, pin->placements[c]);
      node->input_values[0] = uv->x; node->input_values[1] = uv->y;
    }
    if (!candidate.replace_graph(refs[i], std::move(next))) return {false, "Cannot build the Surface Pin graph"};
  }
  const auto label = std::string(pinned.size() > 1 ? "Pin to Surface (" + std::to_string(pinned.size()) + " objects)" : "Pin to Surface");
  auto result = editor_.structural_action(label, [&] { editor_.session_.document = std::move(candidate); return true; });
  if (result.ok && nested)
    result.message = "Pinned the topmost selected artwork; " + std::to_string(nested) +
                     (nested == 1 ? " selected object inside it follows" : " selected objects inside it follow") + " its pin";
  return result;
}

ActionResult TrackingCommands::snap_to_surface(const std::vector<Uuid>& artworks) {
  const auto& document = editor_.session_.document;
  std::vector<AnimationPropertyAddress> zero, one;
  for (const auto& owner : artworks)
    for (const auto& [ref, pin] : surface_pins(document, owner)) {
      const auto addresses = surface_pin_placement_addresses(owner, ref.tag, pin);
      for (std::size_t i = 0; i < addresses.size(); ++i) {
        // Unit corners TL (0, 0), TR (1, 0), BR (1, 1), BL (0, 1).
        const auto& unit = kSurfaceUnitCorners[i / 2];
        ((i % 2 ? unit.y : unit.x) == 0 ? zero : one).push_back(addresses[i]);
      }
    }
  if (zero.empty()) return {false, "Select pinned artwork (Pin to Surface)"};
  auto opened = editor_.session.begin_transaction("Snap to Surface");
  if (!opened.ok) return opened;
  auto result = editor_.node_graphs.edit_graph_values(zero, 0.0);
  if (result.ok) result = editor_.node_graphs.edit_graph_values(one, 1.0);
  if (!result.ok) { (void)editor_.session.cancel_transaction(); return result; }
  return editor_.session.commit_transaction();
}
}  // namespace vecto::core
