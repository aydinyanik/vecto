// Content digest of a Motion Tracker's analysis-mask inputs (TRACK-002; spec 9). It covers exactly
// what the job's TrackingMaskSampler reads: the mask entries and the constraint-motion closure of
// their shapes and of the footage (shapes, ancestors, constraint targets, the tracks Track tags
// follow), plus the footage's clip timing. Content only, never object ids: a reference is written
// as its position in the closure, so a duplicated footage, tracker and mask hierarchy digests
// equal to its source, while moving a mask through any closure node (a constraint target's keys, a
// retracked target track) changes it.
#include "vecto/core/tracking_masks.hpp"
#include "physics_constraint_motion.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_settings.hpp"
#include "vecto/core/surface_stabilize.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/video_intent.hpp"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// The shape nodes a mask entry covers: the shape itself, or a group's shape descendants (the
// sampler's rule).
void entry_shapes(const Document& doc, const Uuid& id, std::vector<Uuid>& out, std::size_t depth = 0) {
  if (depth > 4096) return;
  if (const auto* group = doc.find_group(id)) { for (const auto& child : group->children) entry_shapes(doc, child, out, depth + 1); return; }
  if (tracking_mask_shape_kind(doc, id)) out.push_back(id);
}
bool uuid_text(std::string_view s) noexcept {
  if (s.size() != 36) return false;
  for (std::size_t i = 0; i < 36; ++i) {
    const char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
    else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}
class Digest final {
 public:
  // `self`: the tracker whose masks are digested. Its own tracks' samples are not inputs: a mask that
  // follows one of its surfaces moves when that surface is retracked, and counting the tracker's own
  // results as a mask edit would mark every track older after each retrack (a feedback loop).
  Digest(const Document& doc, std::vector<Uuid> closure, Uuid self) : doc_(doc), closure_(std::move(closure)), self_(std::move(self)) {
    for (std::size_t i = 0; i < closure_.size(); ++i) index_.emplace(closure_[i], i);
  }
  // A reference by position: a closure node, else "outside" (its identity is not an input).
  void reference(ContentHasher& hash, const Uuid& id) const {
    if (id.empty()) { hash << std::uint8_t(0); return; }
    const auto found = index_.find(id);
    if (found == index_.end()) hash << std::uint8_t(1); else hash << std::uint8_t(2) << found->second;
  }
  // `property` with every embedded id written structurally (a path anchor by contour/anchor index,
  // a constraint tag or target by position, a tracker's track by position, a closure node by index).
  std::string property(const Uuid& owner, std::string_view property) const {
    std::string out;
    for (std::size_t at = 0; at < property.size();) {
      if (at + 36 <= property.size() && uuid_text(property.substr(at, 36))) {
        out += local_name(owner, property.substr(at, 36)); at += 36;
      } else out += property[at++];
    }
    return out;
  }
  void node(ContentHasher& hash, const Uuid& id) const {
    hash << std::string_view("node");
    if (const auto parent = doc_.parent_of(id)) reference(hash, *parent); else hash << std::uint8_t(3);
    if (const auto* transform = doc_.transform_of(id)) {
      const auto m = affine_from(*transform); hash << m.a << m.b << m.c << m.d << m.tx << m.ty;
    }
    hash << hash_tracking_mask_geometry(hash, doc_, id);
    // An Envelope wrapping a mask deforms it where it is drawn (Follow Surface, Pin to Surface · Envelope).
    if (const auto* bend = doc_.find_bend(id); bend && bend->kind == DeformerKind::envelope) {
      hash << bend->enabled << bend->targets << bend->width << bend->height << bend->envelope_coordinate_mode
           << bend->envelope_interpolation;
      for (const auto& corner : bend->envelope_corners) hash << corner.x << corner.y;
    }
    // A perspective-stabilized footage maps masks back through its plate warp (its pins and their order).
    if (!surface_stabilizes(doc_, id).empty()) plate(hash, id);
    if (const auto* group = doc_.find_group(id)) { hash << group->children.size(); for (const auto& child : group->children) reference(hash, child); }
    if (const auto* image = doc_.raster.find_image(id)) {
      hash << image->width << image->height;
      if (image->video) {
        // Clip timing maps source frames to the timeline frames their masks are sampled on.
        const auto& v = *image->video;
        hash << v.start_seconds << v.source_in << v.source_out << v.retime.mode << v.retime.speed << v.retime.source_time
             << v.retime.remove_duplicates;
        const auto* board = doc_.owning_artboard(id);
        hash << (board ? doc_.timeline(board->id).fps : doc_.timeline().fps);
      }
    }
    // Tracks in a content order (storage order differs between a source and its copy).
    std::vector<std::pair<std::string, const AnimationTrack*>> tracks;
    const auto& all = doc_.composed_read_animation_tracks();
    const auto visit = [&](const AnimationTrack& track) { if (track.owner == id) tracks.emplace_back(property(id, track.property), &track); };
    if (const auto positions = doc_.animation_track_positions(id)) { for (const auto at : *positions) visit(all[at]); }
    else for (const auto& track : all) visit(track);
    if (doc_.animation_track_positions(id))
      for (const auto& layer : doc_.animation_layers())
        for (const auto& track : layer.tracks) visit(track);
    std::ranges::sort(tracks, {}, &std::pair<std::string, const AnimationTrack*>::first);
    hash << tracks.size();
    for (const auto& [name, track] : tracks) animation(hash, name, *track);
    if (const auto* stack = doc_.object_constraints.find(id)) {
      hash << stack->tags.size();
      for (const auto& tag : stack->tags) constraint(hash, tag);
      hash << stack->fields.size();
      for (const auto& layer : stack->fields) reference(hash, layer.field_id);
    }
    if (const auto* tracker = doc_.motion_tracking.find(id)) hash << tracker->points.size();
    // Node graphs (Follow Surface writes a mask's points through one): content, and the samples of
    // the tracks they read, as for the tracks Track tags follow.
    if (const auto* object = doc_.object_of(id)) {
      hash << object->node_graphs.size();
      for (std::size_t g = 0; g < object->node_graphs.size(); ++g) graph(hash, id, object->node_graphs[g]);
    }
  }
 private:
  void plate(ContentHasher& hash, const Uuid& footage) const {
    const auto* appearance = doc_.appearance.appearance_of(footage);
    if (!appearance) return;
    for (const auto& tag_id : appearance->style_tags) {
      const auto* tag = doc_.appearance.find_style_tag(tag_id);
      const auto* entries = tag ? doc_.effects.effect_entries(tag->definition) : nullptr;
      if (!entries) continue;
      hash << entries->size();
      for (const auto& entry : *entries) {
        hash << entry.type << entry.enabled << entry.group.has_value() << entry.fields.size();
        if (entry.type != EffectType::corner_pin) continue;
        const auto& pin = entry.corner_pin;
        for (const auto member : corner_pin_coordinates) hash << pin.*member;
        hash << pin.strength << pin.coordinate_mode << pin.lens_k1 << pin.lens_k2;
        // The TRACK-004 lens terms enter only when used (existing digests stay current).
        if (pin.lens_model != LensModelKind::brown_conrady || pin.lens_k3 != 0 || pin.lens_p1 != 0 || pin.lens_p2 != 0)
          hash << pin.lens_model << pin.lens_k3 << pin.lens_p1 << pin.lens_p2;
      }
    }
  }
  std::string local_name(const Uuid& owner, std::string_view text) const {
    const Uuid id{std::string(text)};
    if (const auto found = index_.find(id); found != index_.end()) return "#n" + std::to_string(found->second);
    if (const auto* path = doc_.find_path(owner))
      for (std::size_t c = 0; c < path->contours.size(); ++c)
        for (std::size_t a = 0; a < path->contours[c].anchors.size(); ++a)
          if (path->contours[c].anchors[a].id == id) return "#a" + std::to_string(c) + "." + std::to_string(a);
    if (const auto* stack = doc_.object_constraints.find(owner))
      for (std::size_t t = 0; t < stack->tags.size(); ++t) {
        if (stack->tags[t].id == id) return "#t" + std::to_string(t);
        for (std::size_t k = 0; k < stack->tags[t].targets.size(); ++k)
          if (stack->tags[t].targets[k].id == id) return "#t" + std::to_string(t) + "." + std::to_string(k);
      }
    if (const auto* object = doc_.object_of(owner))
      for (std::size_t g = 0; g < object->node_graphs.size(); ++g) {
        const auto& tag = object->node_graphs[g];
        if (tag.id == id) return "#g" + std::to_string(g);
        for (std::size_t n = 0; n < tag.nodes.size(); ++n)
          if (tag.nodes[n].id == id) return "#g" + std::to_string(g) + "." + std::to_string(n);
      }
    if (const auto* tracker = doc_.motion_tracking.find(owner)) {
      std::size_t k{};
      for (const auto& point : tracker->points) { if (point.id == id) return "#p" + std::to_string(k); ++k; }
    }
    return std::string(text);
  }
  void graph(ContentHasher& hash, const Uuid& owner, const NodeGraphTag& tag, std::size_t depth = 0) const {
    if (depth > 16) return;
    hash << tag.enabled << tag.nodes.size() << std::string_view(tag.preset) << !tag.instance_tag.empty();
    // An instance evaluates its source's nodes and settings: their content is the input.
    if (!tag.instance_tag.empty()) {
      reference(hash, tag.instance_owner);
      if (const auto* source = graph_instance_source(doc_, tag)) graph(hash, tag.instance_owner, *source, depth + 1);
    }
    const auto at = [&](const std::optional<Uuid>& id) -> std::int64_t {
      if (!id) return -1;
      const auto found = std::ranges::find(tag.nodes, *id, &PropertyGraphNode::id);
      return found == tag.nodes.end() ? -2 : std::int64_t(found - tag.nodes.begin());
    };
    for (const auto& node : tag.nodes) {
      hash << node.kind << node.inputs.size();
      for (std::size_t i = 0; i < node.inputs.size(); ++i)
        hash << at(node.inputs[i]) << std::string_view(property(owner, i < node.input_outputs.size() ? node.input_outputs[i] : std::string{}));
      for (const auto value : node.input_values) hash << value;
      for (const auto value : node.boolean_values) hash << value;
      for (const auto& value : node.string_values) hash << std::string_view(value);
      for (const auto& p : node.vector_values) hash << p.x << p.y;
      for (std::size_t axis = 0; axis < 3; ++axis)
        hash << node.noise_transform.offset[axis] << node.noise_transform.rotation[axis] << node.noise_transform.scale[axis];
      hash << node.noise_normalize;
      // A track query's scope names its track: written by the track's position in its tracker below.
      if (!graph_samples_track(node.kind)) hash << std::string_view(property(owner, node.scope));
      hash << node.input_properties.size();
      for (const auto& id : node.input_properties) hash << std::string_view(property(owner, id));
      hash << node.reference.absolute << node.reference.path.size();
      for (const auto& step : node.reference.path) hash << std::string_view(step);
      reference(hash, node.reference.target);
      // A group node evaluates its definition: an edit of the definition is an edit of this graph.
      if (node.kind == PropertyGraphNodeKind::group && !node.group_definition.empty())
        if (const auto* definition = doc_.find_node_group(node.group_definition)) graph(hash, owner, *definition, depth + 1);
      if (!graph_samples_track(node.kind)) continue;
      // The sampled track's accepted samples by content (a Retrack moves the followed mask).
      const auto ref = graph_track_of(node);
      const auto* tracker = ref ? doc_.motion_tracking.find(ref->tracker) : nullptr;
      const auto* track = tracker ? tracker->points.find(ref->track) : nullptr;
      if (ref) reference(hash, ref->tracker);
      hash << (track != nullptr);
      if (track) hash << tracker->points.index(ref->track).value_or(0);
      if (ref && ref->tracker == self_) continue;
      if (track && track->samples) hash << std::string_view(track->samples->encoded);
      if (track)
        for (const auto& anchor : track->anchors) {
          hash << anchor.frame.pts << anchor.position.x << anchor.position.y;
          for (const auto& corner : anchor.corners) hash << corner.x << corner.y;
        }
    }
  }
  static void animation(ContentHasher& hash, std::string_view name, const AnimationTrack& track) {
    hash << name << track.value_type << track.enabled << track.color_hue_route << track.settings.before << track.settings.after
         << track.settings.before_repetitions << track.settings.after_repetitions << track.keys.size();
    for (const auto& key : track.keys) {
      hash << key.frame << key.interpolation << key.tangents.mode << key.tangents.incoming << key.tangents.outgoing
           << key.tangents.incoming_weight << key.tangents.outgoing_weight << key.procedure.has_value() << key.departure_procedure.has_value()
           << key.value.index();
      std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, std::string>) hash << std::string_view(value);
        else if constexpr (std::is_same_v<T, Color>) hash << value.red << value.green << value.blue << value.alpha << value.space << value.black;
        else hash << value;
      }, key.value);
    }
  }
  void constraint(ContentHasher& hash, const ConstraintTag& tag) const {
    hash << tag.kind << tag.enabled << tag.strength << tag.space << tag.channels.position_x << tag.channels.position_y
         << tag.channels.rotation << tag.channels.scale_x << tag.channels.scale_y;
    for (const auto& spec : kConstraintTagNumbers) hash << tag.settings.*spec.member;
    for (const auto& spec : kConstraintTagBooleans) hash << tag.settings.*spec.member;
    hash << tag.settings.axis << tag.settings.distance_mode << tag.settings.reference_frame << tag.settings.position_mode
         << tag.settings.rotation_mode << tag.settings.smoothing;
    for (const auto* object : {&tag.ik.end_bone, &tag.ik.end_target, &tag.ik.bend_target}) reference(hash, *object);
    hash << tag.targets.size();
    for (const auto& target : tag.targets) {
      reference(hash, target.object);
      hash << !target.selection.empty() << target.weight << target.offset_rotation << target.offset_position.x << target.offset_position.y
           << target.offset_scale.x << target.offset_scale.y << target.pin.has_value();
      if (target.pin) { reference(hash, target.pin->part); hash << target.pin->point.x << target.pin->point.y; }
      if (!target.track) continue;
      hash << target.track->reference.x << target.track->reference.y << target.track->corners.has_value();
      if (target.track->corners) for (const auto& p : *target.track->corners) hash << p.x << p.y;
      // The followed track's accepted samples by content (a Retrack of the target moves the mask).
      const auto* tracker = doc_.motion_tracking.find(target.object);
      const PointTrackIntent* followed{};
      if (tracker) for (const auto& point : tracker->points) if (point.id == target.track->track) { followed = &point; break; }
      hash << (followed != nullptr);
      if (followed && followed->samples) hash << std::string_view(followed->samples->encoded);
    }
  }
  const Document& doc_;
  std::vector<Uuid> closure_;
  Uuid self_;
  std::unordered_map<Uuid, std::size_t> index_;
};
} // namespace

namespace {
std::uint64_t vector_mask_digest(const Document& doc, const MotionTrackerIntent& tracker, std::vector<Uuid>* inputs) {
  // Entries that mask something (an empty placeholder or a missing shape changes nothing).
  std::vector<const TrackingMask*> entries;
  for (const auto& mask : tracker.masks) if (!mask.shape.empty() && doc.contains_node(mask.shape)) entries.push_back(&mask);
  if (inputs) {
    // The tracker (entries, lens) and every referenced shape id, present or not (an undo can restore it).
    inputs->clear();
    inputs->push_back(tracker.owner);
    for (const auto& mask : tracker.masks) if (!mask.shape.empty()) inputs->push_back(mask.shape);
  }
  if (entries.empty()) return 0;
  // Each entry's own closure and content key; within a run of equal modes the entries take a
  // canonical (content) order, so reordering them changes neither the closure order nor the digest.
  struct Entry final { const TrackingMask* mask; std::vector<Uuid> closure; std::uint64_t key{}; };
  std::vector<Entry> ordered;
  for (const auto* mask : entries) {
    Entry entry{mask, {}, 0};
    std::unordered_set<Uuid> own;
    std::vector<Uuid> nodes{mask->shape}, graph_owners;
    entry_shapes(doc, mask->shape, nodes);
    for (const auto& node : nodes) (void)extend_tracking_mask_closure(doc, node, entry.closure, graph_owners, own);
    const Digest local(doc, entry.closure, tracker.owner);
    ContentHasher key;
    for (const auto& node : entry.closure) local.node(key, node);
    local.reference(key, mask->shape);
    entry.key = key.finish().low;
    ordered.push_back(std::move(entry));
  }
  for (std::size_t begin = 0; begin < ordered.size();) {
    auto end = begin;
    while (end < ordered.size() && ordered[end].mask->mode == ordered[begin].mask->mode) ++end;
    std::stable_sort(ordered.begin() + std::ptrdiff_t(begin), ordered.begin() + std::ptrdiff_t(end),
        [](const Entry& x, const Entry& y) { return x.key < y.key; });
    begin = end;
  }
  // The sampler's closure (the same node set), in that canonical order.
  std::vector<Uuid> closure;
  std::unordered_set<Uuid> seen;
  std::vector<Uuid> graph_owners;
  const auto reach = [&](const Uuid& id) { (void)extend_tracking_mask_closure(doc, id, closure, graph_owners, seen); };
  for (const auto& entry : ordered)
    for (const auto& node : entry.closure) if (seen.insert(node).second) closure.push_back(node);
  const auto footage = doc.motion_tracking.footage(tracker.owner);
  reach(footage);
  const Digest digest(doc, closure, tracker.owner);
  ContentHasher hash;
  hash << std::string_view("tracking-masks-2") << closure.size();
  for (const auto& node : closure) digest.node(hash, node);
  digest.reference(hash, footage);
  // Entries in their canonical order: a run of equal modes is a set (its order does not change the stack).
  for (std::size_t begin = 0; begin < ordered.size();) {
    auto end = begin;
    while (end < ordered.size() && ordered[end].mask->mode == ordered[begin].mask->mode) ++end;
    hash << ordered[begin].mask->mode << (end - begin);
    for (auto at = begin; at < end; ++at) digest.reference(hash, ordered[at].mask->shape);
    begin = end;
  }
  if (inputs) inputs->insert(inputs->end(), closure.begin(), closure.end());
  const auto value = hash.finish().low;
  return value ? value : 1;
}
} // namespace

std::uint64_t tracking_mask_digest(const Document& doc, const MotionTrackerIntent& tracker, std::vector<Uuid>* inputs) {
  const auto vector = vector_mask_digest(doc, tracker, inputs);
  if (tracker.auto_masks == TrackingAutoMasks::off) return vector;
  // Auto Masks: the mode and the models that produce it (a new model makes results older too).
  ContentHasher hash;
  hash << std::string_view("tracking-auto-masks-1") << std::string_view(kTrackingAutoMaskModels);
  hash << tracker.auto_masks << vector;
  const auto value = hash.finish().low;
  return value ? value : 1;
}
TrackingAnalysisInputs tracking_analysis_inputs(const Document& doc, const MotionTrackerIntent& tracker, std::vector<Uuid>* inputs) {
  return {tracking_mask_digest(doc, tracker, inputs), tracking_lens_digest(tracker.lens)};
}
} // namespace vecto::core
