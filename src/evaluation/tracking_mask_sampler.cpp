#include "vecto/core/tracking_masks.hpp"
#include "physics_constraint_motion.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/tracking_plate_warp.hpp"
#include <algorithm>
#include <functional>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// The shape nodes a mask entry covers: the shape itself, or a group's shape descendants.
void shape_nodes(const Document& doc, const Uuid& id, std::vector<Uuid>& out, std::size_t depth = 0) {
  if (depth > 4096) return;
  if (const auto* group = doc.find_group(id)) { for (const auto& child : group->children) shape_nodes(doc, child, out, depth + 1); return; }
  if (tracking_mask_shape_kind(doc, id)) out.push_back(id);
}
// The objects a graph reads: the trackers of its track queries (Track/Surface Sample, Surface
// Stabilize), the objects its nodes reference (an animated property another object holds), and an
// instance's source graph and its owner (whose animation drives the instance's settings); groups
// and instances are followed to their definitions.
void graph_inputs(const Document& doc, const NodeGraphTag& graph, std::vector<Uuid>& out, std::size_t depth = 0) {
  if (depth > 16) return;
  if (!graph.instance_tag.empty()) {
    if (!graph.instance_owner.empty()) out.push_back(graph.instance_owner);
    if (const auto* source = graph_instance_source(doc, graph)) graph_inputs(doc, *source, out, depth + 1);
  }
  for (const auto& node : graph.nodes) {
    if (graph_samples_track(node.kind))
      if (const auto ref = graph_track_of(node); ref && !ref->tracker.empty()) out.push_back(ref->tracker);
    if (!node.reference.target.empty()) out.push_back(node.reference.target);
    if (node.kind == PropertyGraphNodeKind::group && !node.group_definition.empty())
      if (const auto* definition = doc.find_node_group(node.group_definition)) graph_inputs(doc, *definition, out, depth + 1);
  }
}
// The enabled Envelopes deforming `node`'s outline, innermost first, with their world matrices: the
// hierarchy maps a shape through each in the Envelope's cage space (Pin to Surface · Envelope and
// Follow Surface wrap their shapes in one). Other deformer kinds do not move analysis masks.
struct MaskEnvelope final {
  const BendIntent* bend{};
  AffineTransform world, inverse;
};
bool mask_envelopes(const Document& doc, const Uuid& node, std::vector<MaskEnvelope>& out) {
  out.clear();
  std::size_t depth{};
  for (auto at = doc.parent_of(node); at && depth < 4096; at = doc.parent_of(*at), ++depth) {
    const auto* bend = doc.find_bend(*at);
    if (!bend || bend->kind != DeformerKind::envelope || !bend->enabled || bend->targets == DeformerTargets::material ||
        envelope_identity(*bend))
      continue;
    const auto world = doc.world_matrix(*at);
    const auto inverse = world ? vecto::core::inverse(*world) : std::nullopt;
    if (!inverse) return false;
    out.push_back({bend, *world, *inverse});
  }
  return true;
}
double maximum_scale(const AffineTransform& m) noexcept {
  return std::max({std::hypot(m.a, m.b), std::hypot(m.c, m.d), 1e-9});
}
} // namespace

bool extend_tracking_mask_closure(const Document& doc, const Uuid& node, std::vector<Uuid>& nodes,
                                  std::vector<Uuid>& graph_owners, std::unordered_set<Uuid>& seen) {
  bool constrained{};
  std::vector<Uuid> pending{node};
  while (!pending.empty()) {
    const auto at = pending.back();
    pending.pop_back();
    auto found = constraint_motion_closure(doc, at);
    constrained = constrained || found.constrained;
    for (const auto& reached : found.nodes) {
      if (!seen.insert(reached).second) continue;
      nodes.push_back(reached);
      // Node graphs on a closure node run before its constraints, as in the frame pass: what they
      // sample (the trackers and their footage chain) moves the mask too.
      const auto* object = doc.object_of(reached);
      if (!object || object->node_graphs.empty()) continue;
      graph_owners.push_back(reached);
      std::vector<Uuid> inputs;
      for (const auto& graph : object->node_graphs) if (graph.enabled) graph_inputs(doc, graph, inputs);
      for (const auto& input : inputs) if (!seen.contains(input) && doc.contains_node(input)) pending.push_back(input);
    }
  }
  return constrained;
}
std::shared_ptr<const TrackingMaskSampler> TrackingMaskSampler::make(std::shared_ptr<const Document> document, const Uuid& tracker_id) {
  if (!document) return nullptr;
  const auto* tracker = document->motion_tracking.find(tracker_id);
  if (!tracker || std::ranges::none_of(tracker->masks, [](const TrackingMask& m) { return !m.shape.empty(); })) return nullptr;
  auto sampler = std::make_shared<TrackingMaskSampler>();
  sampler->footage_ = document->motion_tracking.footage(tracker_id);
  std::unordered_set<Uuid> closure;
  const auto reach = [&](const Uuid& id) {
    if (extend_tracking_mask_closure(*document, id, sampler->closure_, sampler->graph_owners_, closure)) sampler->constrained_ = true;
  };
  for (const auto& mask : tracker->masks) {
    if (mask.shape.empty() || !document->contains_node(mask.shape)) continue;
    sampler->masks_.push_back(mask);
    std::vector<Uuid> nodes{mask.shape};
    shape_nodes(*document, mask.shape, nodes);
    for (const auto& node : nodes) reach(node);
  }
  if (sampler->masks_.empty()) return nullptr;
  reach(sampler->footage_);
  sampler->graph_owner_set_.insert(sampler->graph_owners_.begin(), sampler->graph_owners_.end());
  if (!sampler->graph_owners_.empty()) sampler->graph_cache_ = std::make_shared<GraphEvaluationCache>();
  sampler->document_ = std::move(document);
  return sampler;
}
std::vector<TrackingMaskOutline> TrackingMaskSampler::outlines(double frame, Point source_size) const {
  std::vector<TrackingMaskOutline> result;
  // Only the closure's animation, node graphs and constraints: what moves the masks and the plate.
  auto work = sampled_owners_at_frame(*document_, frame, closure_).scratch();
  if (!graph_owners_.empty()) {
    // Graph-written geometry (a Follow Surface path's points) and transforms, as the frame pass
    // writes them: only the closure's own graphs run, against the run's snapshot.
    const auto graphs = evaluate_node_graphs(work, frame, document_.get(), graph_cache_.get(), {}, {},
        std::function<bool(const Uuid&)>([this](const Uuid& owner) { return graph_owner_set_.contains(owner); }));
    apply_graph_writes(work, graphs.writes, work.mutation_revision(), {});
  }
  if (constrained_) {
    EvalContext fields;
    fields.authored = document_.get();
    fields.sampled = &work;
    fields.frame = frame;
    std::vector<Uuid> owners, changed;
    // Every member shape (a constraint on a group member moves that member) and the plate.
    for (const auto& mask : masks_) { owners.push_back(mask.shape); shape_nodes(work, mask.shape, owners); }
    owners.push_back(footage_);
    (void)solve_object_constraints(work, fields, {}, changed, {.owners = owners});
  }
  const auto* image = work.raster.find_image(footage_);
  const auto footage_world = work.world_matrix(footage_);
  const auto to_footage = footage_world ? inverse(*footage_world) : std::nullopt;
  if (!image || !to_footage || !(image->width > 0) || !(image->height > 0) || !(source_size.x > 0) || !(source_size.y > 0)) return result;
  // Footage-local -> source px (the markers' mapping, tracking_local_to_source) as one affine, so
  // curves flatten to a tolerance in source px.
  const double sx = source_size.x / image->width, sy = source_size.y / image->height;
  const AffineTransform to_source{sx, 0, 0, sy, .5 * source_size.x, .5 * source_size.y};
  // A perspective-stabilized footage: a mask drawn over the displayed plate maps back through the
  // plate warp into the raw plate the analysis reads (tracking_plate_warp.hpp).
  const auto plate = tracking_plate_warp(work, footage_);
  std::vector<MaskEnvelope> envelopes;
  for (const auto& mask : masks_) {
    std::vector<Uuid> nodes;
    shape_nodes(work, mask.shape, nodes);
    // One outline per member shape, each with its own fill rule: the entry is their union (an
    // entry without any keeps one empty outline, so the stack's start rule stays its own).
    const auto first = result.size();
    for (const auto& node : nodes) {
      const auto world = work.world_matrix(node);
      if (!world || !mask_envelopes(work, node, envelopes)) continue;
      TrackingMaskOutline outline;
      outline.mode = mask.mode;
      if (envelopes.empty() && !plate.warp) {
        if (!tracking_mask_contours(work, node, compose(to_source, compose(*to_footage, *world)), outline.contours, outline.even_odd, .25)) continue;
      } else {
        // Flattened in the innermost Envelope's cage space (else footage local), then each vertex is
        // mapped through the Envelopes and the plate warp: a perspective map keeps the chords exact,
        // so the flattening tolerance is a quarter of the source-pixel one (Jacobians up to 4).
        const auto outer = envelopes.empty() ? AffineTransform{} : envelopes.back().world;
        const double tolerance = .25 / (4 * maximum_scale(compose(to_source, compose(*to_footage, outer))));
        const auto space = envelopes.empty() ? compose(*to_footage, *world) : compose(envelopes.front().inverse, *world);
        if (!tracking_mask_contours(work, node, space, outline.contours, outline.even_odd, tolerance)) continue;
        bool mapped = true;
        for (auto& contour : outline.contours)
          for (auto& vertex : contour) {
            for (std::size_t e = 0; e < envelopes.size(); ++e) {
              const auto& envelope = envelopes[e];
              vertex = envelope_map_point(*envelope.bend, {0, 0, envelope.bend->width, envelope.bend->height}, vertex);
              vertex = transform_point(e + 1 < envelopes.size() ? compose(envelopes[e + 1].inverse, envelope.world)
                                                                : compose(*to_footage, envelope.world), vertex);
            }
            const auto raw = plate.to_raw(vertex);
            mapped = mapped && raw.has_value();
            vertex = transform_point(to_source, raw.value_or(vertex));
          }
        if (!mapped) continue;
      }
      if (!outline.contours.empty()) result.push_back(std::move(outline));
    }
    if (result.size() == first) result.push_back({mask.mode, {}, false});
  }
  return result;
}
AnalysisMask TrackingMaskSampler::raster(double frame, std::uint32_t width, std::uint32_t height) const {
  const auto shapes = outlines(frame, {double(width), double(height)});
  return rasterize_tracking_masks(shapes, width, height);
}
} // namespace vecto::core
