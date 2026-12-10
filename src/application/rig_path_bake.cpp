#include "vecto/core/rig_bake.hpp"
#include "../evaluation/coherent_path_fit.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/rig_binding.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <unordered_set>

namespace vecto::core {
namespace {
const BendIntent* rig_binding_of(const Document& doc, const Uuid& id) {
  const auto* bend = doc.find_bend(id);
  return bend && bend->kind == DeformerKind::rig_binding ? bend : nullptr;
}
bool path_like(const Document& doc, const Uuid& id) {
  return doc.find_path(id) || doc.find_primitive(id);
}
bool animated(const Document& doc, const Uuid& owner, std::string_view prefix) {
  return std::ranges::any_of(doc.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == owner && track.enabled && !track.keys.empty() && track.property.starts_with(prefix);
  });
}

// The bound shapes of `binding`, or why it cannot be baked. Its host (parent)
// holds paths, rectangles, primitives and plain Groups only, none of which move
// on their own.
struct BindingScope final {
  Uuid host;
  std::vector<Uuid> shapes;
  std::string problem;
};
BindingScope binding_scope(const Document& doc, const Uuid& id) {
  BindingScope scope;
  const auto* binding = rig_binding_of(doc, id);
  const auto host = binding ? doc.parent_of(id) : std::nullopt;
  if (!binding || !host) { scope.problem = "Select bound artwork or its Rig Binding"; return scope; }
  scope.host = *host;
  const auto name = [&](const Uuid& node) { return std::string(doc.name_of(node)); };
  if (!binding->enabled) { scope.problem = name(id) + " is disabled"; return scope; }
  std::vector<Uuid> route;
  for (const auto& bone : binding->rig_binding.route) route.push_back(bone.bone);
  if (auto problem = rig_binding_route_problem(doc, route); !problem.empty()) { scope.problem = std::move(problem); return scope; }
  for (auto node = std::optional{*host}; node; node = doc.parent_of(*node))
    if (animated(doc, *node, "transform.") || doc.object_constraints.find(*node)) {
      scope.problem = name(*node) + " moves on its own; bake its motion to the Bones or keep it still";
      return scope;
    }
  if (animated(doc, id, "transform.")) { scope.problem = name(id) + " moves on its own"; return scope; }
  const auto visit = [&](auto&& self, const Uuid& node) -> void {
    if (!scope.problem.empty()) return;
    if (node == id || rig_binding_of(doc, node)) return;
    const auto* group = doc.find_group(node);
    if (is_image_field_source(doc, node)) scope.problem = "Images and paint cels cannot be baked to paths (" + name(node) + ")";
    else if (path_like(doc, node)) {
      if (animated(doc, node, "transform.") || animated(doc, node, "path.") ||
          animated(doc, node, "primitive."))
        scope.problem = name(node) + " animates its own shape or transform";
      else scope.shapes.push_back(node);
    } else if (!group || group->bone) {
      scope.problem = "Only paths, rectangles, primitives and plain Groups can be baked to paths (" + name(node) + ")";
    } else if (animated(doc, node, "transform.")) {
      scope.problem = name(node) + " moves on its own";
    }
    if (const auto* children = doc.children_of(node))
      for (const auto& child : *children) self(self, child);
  };
  visit(visit, *host);
  if (scope.problem.empty() && scope.shapes.empty()) scope.problem = name(*host) + " holds no paths to bake";
  return scope;
}

// Sample events: the range ends and every key of the tracks that pose the binding.
std::set<double> bake_events(const Document& doc, const BendIntent& binding, const RigBakeOptions& options) {
  std::set<double> events{double(options.first), double(options.last)};
  auto owners = rig_route_owners(doc, binding);
  owners.insert(binding.id);
  for (const auto& track : doc.composed_read_animation_tracks())
    if (track.enabled && owners.contains(track.owner))
      for (const auto& key : track.keys)
        if (key.frame > options.first && key.frame < options.last) events.insert(key.frame);
  return events;
}

// One Linear track per moving anchor channel; constant channels keep the base.
std::size_t install_tracks(Document& doc, const Uuid& owner, const std::vector<std::pair<std::string, std::vector<double>>>& channels,
                           const std::vector<ShapeKey>& keys) {
  std::size_t count{};
  for (const auto& [property, values] : channels) {
    if (std::ranges::all_of(values, [&](double v) { return std::abs(v - values.front()) <= 1e-9; })) continue;
    AnimationTrack track{make_uuid_v7(), owner, property, AnimationValueType::number, true, {}};
    for (std::size_t i = 0; i < keys.size(); ++i) {
      AnimationKey key(make_uuid_v7(), keys[i].frame, values[i]);
      key.interpolation = keys[i].hold ? AnimationInterpolation::step : AnimationInterpolation::linear;
      track.keys.push_back(std::move(key));
    }
    count += track.keys.size();
    if (!doc.paste_animation_track(track, {owner, property})) return std::size_t(-1);
  }
  return count;
}

// Fixed-topology contours of the fitted keys (anchors at span starts) and their
// path-point channels, one value per key.
struct BakedPath final {
  std::vector<PathContourIntent> contours;
  std::vector<std::pair<std::string, std::vector<double>>> channels;
};
BakedPath baked_path(const PathFit& fit, const std::vector<ShapeKey>& keys) {
  BakedPath result;
  std::size_t first{};
  for (const auto& contour : fit.contours) {
    const auto n = contour.spans.size();
    const auto anchors = contour.closed ? n : n + 1;
    PathContourIntent value;
    value.id = make_uuid_v7();
    value.closed = contour.closed;
    for (std::size_t s = 0; s < n; ++s) value.segments.push_back(make_uuid_v7());
    // Position, incoming and outgoing handle (relative) of anchor j in one key.
    const auto point = [&](const std::vector<ShapeCubic>& c, std::size_t j) {
      const Point p = j < n ? c[first + j][0] : c[first + n - 1][3];
      const auto relative = [&](Point q) { return Point{q.x - p.x, q.y - p.y}; };
      std::optional<Point> in, out;
      if (contour.closed || j > 0) in = relative(c[first + (j + n - 1) % n][2]);
      if (j < n) out = relative(c[first + j][1]);
      return std::tuple{p, in, out};
    };
    for (std::size_t j = 0; j < anchors; ++j) {
      const auto [p, in, out] = point(keys.front().cubics, j);
      PathAnchorIntent anchor;
      anchor.id = make_uuid_v7();
      anchor.position = p;
      anchor.incoming = in;
      anchor.outgoing = out;
      anchor.type = PathPointType::corner;
      std::array<std::vector<double>, 6> values;
      for (const auto& key : keys) {
        const auto [kp, kin, kout] = point(key.cubics, j);
        const std::array<double, 6> v{kp.x, kp.y, kin.value_or(Point{}).x, kin.value_or(Point{}).y,
                                      kout.value_or(Point{}).x, kout.value_or(Point{}).y};
        for (std::size_t f = 0; f < 6; ++f) values[f].push_back(v[f]);
      }
      for (std::size_t f = 0; f < 6; ++f) {
        if ((f == 2 || f == 3) && !in) continue;
        if ((f == 4 || f == 5) && !out) continue;
        result.channels.emplace_back(path_point_animation_property(anchor.id, kPathPointAnimationFields[f]), std::move(values[f]));
      }
      value.anchors.push_back(std::move(anchor));
    }
    result.contours.push_back(std::move(value));
    first += n;
  }
  return result;
}
}  // namespace

RigPathBakePreview preview_rig_path_bake(const Document& doc, const std::vector<Uuid>& selection, const RigBakeOptions& options) {
  RigPathBakePreview result;
  const auto add = [&](const Uuid& id) {
    if (std::ranges::find(result.bindings, id) == result.bindings.end()) result.bindings.push_back(id);
  };
  for (const auto& id : selection) {
    if (rig_binding_of(doc, id)) { add(id); continue; }
    if (const auto* children = doc.children_of(id))
      for (const auto& child : *children)
        if (rig_binding_of(doc, child)) add(child);
  }
  if (result.bindings.empty()) { result.error = "Select bound artwork or its Rig Binding"; return result; }
  if (options.last < options.first || options.last - options.first > kRigBakeFrameLimit) {
    result.error = "Choose an end frame after the start frame (at most 100000 frames)";
    return result;
  }
  for (const auto& id : result.bindings) {
    const auto scope = binding_scope(doc, id);
    if (!scope.problem.empty()) { result.error = scope.problem; return result; }
    result.paths += scope.shapes.size();
  }
  return result;
}

RigBakeResult prepare_rig_path_bake(std::shared_ptr<const Document> source, const std::vector<Uuid>& bindings,
                                    const RigBakeOptions& options, std::stop_token stop,
                                    const std::function<void(std::size_t, std::size_t)>& progress) {
  RigBakeResult result;
  result.source = source;
  const auto& doc = *source;
  const auto preview = preview_rig_path_bake(doc, bindings, options);
  if (!preview.error.empty()) { result.error = preview.error; return result; }
  const auto* board = doc.owning_artboard(bindings.front());
  if (!board || std::ranges::any_of(bindings, [&](const Uuid& id) { return doc.owning_artboard(id) != board; })) {
    result.error = "Bake the bindings of one artboard at a time";
    return result;
  }
  // Sampling copy: constraints become Direct keys first, as for Lottie export.
  auto sampling = std::make_shared<Document>(doc);
  if (auto tags = preview_rig_bake(doc, {}, options); !tags.tags.empty()) {
    std::erase_if(tags.tags, [&](const Uuid& tag) {
      const auto owner = doc.object_constraints.owner_of_tag(tag);
      return !owner || doc.owning_artboard(*owner) != board;
    });
    if (!tags.tags.empty()) {
      if (!tags.error.empty()) { result.error = "The rig's constraints could not be sampled: " + tags.error; return result; }
      auto baked = prepare_rig_bake(source, tags.tags, options, stop);
      if (baked.cancelled) { result.cancelled = true; return result; }
      if (!baked.error.empty() || !baked.candidate) { result.error = "The rig's constraints could not be sampled: " + baked.error; return result; }
      *sampling = std::move(*baked.candidate);
    }
  }
  // The undeformed source shapes in their evaluated item spaces.
  Document neutral = *sampling;
  for (const auto& id : bindings) {
    auto value = *neutral.find_bend(id);
    value.enabled = false;
    if (!neutral.replace_bend(id, std::move(value))) { result.error = "The bindings could not be prepared"; return result; }
  }
  RectangleEvaluator evaluator;
  (void)evaluator.evaluate_frame(neutral, options.first, board->id);
  CoherentFitBudget budget{*sampling, stop, kRigPathBakeTolerance};
  Document scratch = *sampling;
  std::uint64_t revision{};
  Document candidate = doc;
  std::size_t done{};
  try {
    for (const auto& id : bindings) {
      const auto scope = binding_scope(doc, id);
      const auto& binding = *sampling->find_bend(id);
      DeformerSampler sampler{budget, scratch, id, revision};
      prepare_rig_sampler(sampler, binding);
      const auto events = bake_events(*sampling, binding, options);
      const auto parent = doc.parent_of(scope.host);
      const auto* siblings = parent ? doc.children_of(*parent) : &board->children;
      const auto at = std::ranges::find(*siblings, scope.host);
      std::size_t index = std::size_t(at - siblings->begin()) + 1;
      const auto parent_world = parent ? candidate.world_matrix(*parent) : std::optional{affine_from(board->transform)};
      const auto parent_back = parent_world ? inverse(*parent_world) : std::nullopt;
      if (!parent_back) { result.error = "The bound artwork's parent has a singular transform"; return result; }
      std::unordered_set<Uuid> baked;
      for (const auto& item : evaluator.scene().items.view()) {
        budget.check();
        if (std::ranges::find(scope.shapes, item.owner) == scope.shapes.end() || baked.contains(item.owner)) continue;
        const auto name = std::string(doc.name_of(item.owner));
        if (item.modifiers != std::vector<Uuid>{id}) throw std::runtime_error(name + ": another modifier also deforms it");
        const auto mapping = std::ranges::find(item.modifier_mappings, id, &ModifierMapping::modifier);
        const auto back = mapping == item.modifier_mappings.end() ? std::nullopt : inverse(mapping->host_world);
        if (!item.path || item.text_paint_plan || item.paint_raster || !back)
          throw std::runtime_error(name + " has no bakeable vector path");
        baked.insert(item.owner);
        DeformerLink link{&sampler, mapping->host_world, *back, {}, {}, item.owner};
        link.context.quality = EvaluationQuality::final;
        link.context.host_to_document = mapping->host_world;
        const auto shape = transform_canonical_path(item.path, compose(*back, item.world_matrix));
        PathFit fit{budget, {link}, *shape, mapping->host_world};
        // Full spatial checks at keys and every quarter frame seed the shared schedule.
        auto seeds = events;
        for (double frame = options.first; frame <= options.last; frame += 0.25) seeds.insert(frame);
        for (const auto frame : seeds) fit.refine(frame);
        TemporalFit temporal{fit};
        const auto keys = temporal.run(events);
        // The copy sits after the bound object, in its parent, with the binding's frame.
        HierarchyTarget target{board->id, parent, index++};
        std::string error;
        const auto copies = candidate.hierarchy.duplicate_hierarchy({item.owner}, target, &error);
        if (copies.size() != 1) throw std::runtime_error(error.empty() ? name + " could not be copied" : error);
        if (const auto* children = candidate.children_of(copies.front()); children && !children->empty())
          if (!candidate.erase_nodes(*children)) throw std::runtime_error(name + ": the copy's children could not be removed");
        const auto transform = decompose(compose(*parent_back, mapping->host_world));
        if (!transform) throw std::runtime_error(name + ": the binding's frame cannot be expressed as a transform");
        auto path = baked_path(fit, keys);
        auto intent = editable_path_from_canonical({}, copies.front(), name + " Baked", *transform, parent, {});
        intent.contours = std::move(path.contours);
        if (!candidate.replace_with_path(copies.front(), std::move(intent)))
          throw std::runtime_error(name + ": the baked path could not be created");
        const auto installed = install_tracks(candidate, copies.front(), path.channels, keys);
        if (installed == std::size_t(-1)) throw std::runtime_error(name + ": the baked keys could not be installed");
        result.keys += installed;
        if (progress) progress(++done, preview.paths);
      }
      if (!candidate.set_visibility({scope.host}, Visibility::off)) throw std::runtime_error("The bound artwork could not be hidden");
    }
  } catch (const std::exception& error) {
    if (stop.stop_requested()) { result.cancelled = true; return result; }
    result.error = error.what();
    return result;
  }
  result.samples = budget.probe_samples;
  result.candidate = std::move(candidate);
  return result;
}
}  // namespace vecto::core
