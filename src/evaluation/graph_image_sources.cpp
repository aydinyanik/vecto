#include "graph_image_sources.hpp"

#include "graph_attribute_raster.hpp"
#include "graph_image_program.hpp"
#include "graph_viewer_scene.hpp"

#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

namespace vecto::core {
namespace {

// Scenes kept while what they are made of is unchanged, so an unchanged source keeps its
// identity and the renderer keeps the branches it feeds (skia_fx_branch_cache.hpp). Per
// evaluation thread; bounded by dropping every entry when full.
constexpr std::size_t kMaximumKeptScenes = 256;

struct KeptRasterize final {
  GraphGeometryPtr geometry;
  std::vector<AppearanceEntry> appearance;
  AffineTransform placement;
  Uuid artboard;
  std::shared_ptr<const EvaluatedScene> scene;
};

struct KeptAttribute final {
  bool stored{};
  GraphGeometryPtr geometry;
  std::string name;
  bool data{};
  AffineTransform placement;
  Uuid artboard;
  std::shared_ptr<const EvaluatedScene> scene;
  std::string warning;
};

struct KeptOriginal final {
  std::vector<DrawItem> items;
  std::shared_ptr<const EvaluatedScene> scene;
};

thread_local std::unordered_map<std::string, KeptRasterize> kept_rasterize;
thread_local std::unordered_map<std::string, KeptOriginal> kept_originals;
thread_local std::unordered_map<std::string, KeptAttribute> kept_attributes;
// Another object an Image Trace reads through Object Image, kept while it draws the same.
thread_local std::unordered_map<std::string, KeptOriginal> kept_traced_objects;

// Owner-local scenes of an Image Trace's Rasterize nodes (the canvas keeps its own).
constexpr std::string_view kTraceScenes = "trace:";

template <class Map>
void bound(Map& map) {
  if (map.size() >= kMaximumKeptScenes) map.clear();
}

std::shared_ptr<const EvaluatedScene> scene_of(std::vector<DrawItem> items) {
  auto scene = std::make_shared<EvaluatedScene>();
  // A transparent board over the items (each drawn on its own board): the scene draws only
  // them, unclipped.
  Rect extent;
  for (const auto& item : items) extent = united(extent, item.visual_bounds);
  extent = padded(extent, 1.0);
  for (const auto& item : items) {
    if (std::ranges::find(scene->artboards, item.artboard_owner, &EvaluatedArtboard::id) != scene->artboards.end())
      continue;
    EvaluatedArtboard board;
    board.id = item.artboard_owner;
    board.width = extent.width;
    board.height = extent.height;
    board.transform.position = {extent.x, extent.y};
    board.color = Color{0, 0, 0, 0};
    board.world_bounds = extent;
    scene->artboards.push_back(std::move(board));
  }
  scene->artboard_bounds = extent;
  scene->items = std::move(items);
  scene->paint_identity = std::make_shared<const std::uint8_t>(0);
  return scene;
}

// The items' extent in the object's own space.
Rect owner_extent(const EvaluatedScene& scene, const AffineTransform& to_owner) {
  Rect extent;
  for (const auto& item : scene.items) extent = united(extent, item.visual_bounds);
  return extent.empty() ? extent : transformed_bounds(extent, to_owner);
}

// Rasterize's geometry drawn with its fills, each member as its own item so per-member fills
// (Index Gradient, Object Bounds mapping) work as on any generated geometry.
std::vector<DrawItem> rasterize_items(const GraphGeometry& geometry, const EffectEntry& member, const Uuid& owner,
                                      const Uuid& artboard, AffineTransform node_matrix) {
  std::vector<EvaluatedAppearanceEntry> entries;
  for (const auto& entry : member.rasterize_appearance)
    if (entry.enabled) entries.push_back(evaluate_appearance_entry(entry, std::nullopt, owner));
  std::vector<DrawItem> items;
  if (entries.empty()) return items;
  items.reserve(geometry.members.size());
  for (const auto& source : geometry.members) {
    if (!source.path) continue;
    DrawItem item;
    item.owner = owner;
    item.artboard_owner = artboard;
    item.path = source.path;
    item.canonical_filled_region = source.filled_region;
    item.world_matrix = compose(node_matrix, source.local_matrix);
    item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
    item.local_bounds = source.path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.member_index = source.index;
    item.member_count = source.count;
    auto program = entries;
    for (auto& entry : program) {
      entry.mapping_bounds = item.local_bounds;
      entry.mapping_world = item.world_matrix;
    }
    item.appearance_program = std::move(program);
    item.appearance_resolved = true;
    update_appearance_visual_bounds(item);
    items.push_back(std::move(item));
  }
  return items;
}

// Rasterize draws the same of both geometries (what rasterize_items reads of each member). A
// geometry read from an object is a new value every evaluation, with unchanged outlines in
// new allocations, so the outlines are compared by content.
bool same_rasterized_geometry(const GraphGeometryPtr& kept, const GraphGeometryPtr& next) {
  if (kept == next) return true;
  if (!kept || !next) return false;
  return std::ranges::equal(kept->members, next->members, [](const GraphGeometry::Member& a, const GraphGeometry::Member& b) {
    const bool same_path = a.path == b.path || (a.path && b.path && *a.path == *b.path);
    return same_path && a.filled_region == b.filled_region && a.local_matrix == b.local_matrix &&
           a.index == b.index && a.count == b.count;
  });
}

// `kept_as` keeps the canvas's scenes apart from an Image Trace's (owner-local) ones.
// `placed` is the Rasterize node as graph evaluation names it: `member`'s own id, or its
// placement path when the node sits inside a Node Group (the definition's member is shared,
// each placement draws its own geometry).
std::shared_ptr<const EvaluatedScene> rasterize_scene(const std::unordered_map<std::string, GraphGeometryPtr>& rasterized,
                                                      const EffectEntry& member, const Uuid& placed, const Uuid& node,
                                                      const Uuid& owner, const Uuid& artboard,
                                                      AffineTransform node_matrix, std::string_view kept_as = {}) {
  const auto key = graph_rasterize_key(node, placed);
  const auto found = rasterized.find(key);
  if (found == rasterized.end() || !found->second) return nullptr;
  auto& kept = kept_rasterize[std::string(kept_as) + key];
  if (kept.scene && kept.appearance == member.rasterize_appearance && kept.placement == node_matrix &&
      kept.artboard == artboard && same_rasterized_geometry(kept.geometry, found->second))
    return kept.scene;
  bound(kept_rasterize);
  auto& fresh = kept_rasterize[std::string(kept_as) + key];
  fresh.geometry = found->second;
  fresh.appearance = member.rasterize_appearance;
  fresh.placement = node_matrix;
  fresh.artboard = artboard;
  fresh.scene = scene_of(rasterize_items(*found->second, member, owner, artboard, node_matrix));
  return fresh.scene;
}

// Rasterize Attribute's geometry drawn with its named attribute (graph_attribute_raster.hpp);
// `warning` tells why curves draw nothing. Null when nothing draws.
std::shared_ptr<const EvaluatedScene> rasterize_attribute_scene(
    const std::unordered_map<std::string, GraphGeometryPtr>& rasterized, const Document& document, const Uuid& node,
    const Uuid& member, const Uuid& owner, const Uuid& artboard, AffineTransform node_matrix, std::string& warning,
    std::string_view kept_as = {}) {
  // A node inside a Node Group is named by its placement path; its definition holds it.
  const auto holder = graph_member_holder(document, node, member);
  const auto* graph = graph_effect_tag(document, holder.owner, holder.node);
  const auto* source = graph ? graph_node(*graph, holder.node) : nullptr;
  if (!source) return nullptr;
  const auto key = graph_rasterize_key(node, member);
  const auto found = rasterized.find(key);
  if (found == rasterized.end() || !found->second) return nullptr;
  const auto name = std::string(rasterize_attribute_name(*source));
  const bool data = image_source_interpretation(*source) == ImageOutputInterpretation::data;
  const auto& kept = kept_attributes[std::string(kept_as) + key];
  if (kept.stored && kept.geometry == found->second && kept.name == name && kept.data == data &&
      kept.placement == node_matrix && kept.artboard == artboard) {
    warning = kept.warning;
    return kept.scene;
  }
  bound(kept_attributes);
  auto& fresh = kept_attributes[std::string(kept_as) + key];
  auto drawn = rasterize_attribute_items(found->second, name, data, owner, artboard, node_matrix);
  fresh.stored = true;
  fresh.geometry = found->second;
  fresh.name = name;
  fresh.data = data;
  fresh.placement = node_matrix;
  fresh.artboard = artboard;
  fresh.scene = drawn.items.empty() ? nullptr : scene_of(std::move(drawn.items));
  fresh.warning = std::move(drawn.warning);
  warning = fresh.warning;
  return fresh.scene;
}

// The same drawing as before (equal paths, placement and paint).
bool same_drawing(const std::vector<DrawItem>& kept, const std::vector<DrawItem>& items) {
  if (kept.size() != items.size()) return false;
  for (std::size_t index = 0; index < items.size(); ++index) {
    const auto& a = kept[index];
    const auto& b = items[index];
    const bool same_path = a.path == b.path || (a.path && b.path && *a.path == *b.path);
    if (!same_path || !(a.world_matrix == b.world_matrix) ||
        !std::ranges::equal(a.appearance_program.view(), b.appearance_program.view()) ||
        a.style_program.size() != b.style_program.size())
      return false;
    for (std::size_t style = 0; style < b.style_program.size(); ++style)
      if (!std::ranges::equal(a.style_program[style].entries.view(), b.style_program[style].entries.view())) return false;
  }
  return true;
}

// Object Image of the object itself, Original: its own geometry with its fill and stroke,
// none of its FX.
std::shared_ptr<const EvaluatedScene> original_scene(const Uuid& node, const std::vector<DrawItem>& items) {
  std::vector<DrawItem> original;
  original.reserve(items.size());
  for (const auto& item : items) {
    auto drawn = item;
    std::vector<EvaluatedStyleProgram> entries;
    // The graph program (first) holds every Style's fill and stroke; the FX are left out.
    if (!item.style_program.empty()) {
      const auto& graph = item.style_program[0];
      entries.push_back(EvaluatedStyleProgram{graph.tag, graph.definition, graph.entries, {}});
    }
    drawn.style_program = std::move(entries);
    update_appearance_visual_bounds(drawn);
    original.push_back(std::move(drawn));
  }
  const auto key = node.text();
  auto& kept = kept_originals[key];
  if (kept.scene && same_drawing(kept.items, original)) return kept.scene;
  bound(kept_originals);
  auto& fresh = kept_originals[key];
  fresh.scene = scene_of(original);
  fresh.items = std::move(original);
  return fresh.scene;
}

// The carrier's outline: the object's own geometry (selection and hit testing use it), or
// the image's frame when the object has none.
std::shared_ptr<const CanonicalPath> carrier_path(const std::vector<DrawItem>& items, AffineTransform node_matrix,
                                                  const AffineTransform& to_owner, Rect frame) {
  if (items.size() == 1 && items.front().path && items.front().world_matrix == node_matrix) return items.front().path;
  auto combined = std::make_shared<CanonicalPath>();
  for (const auto& item : items) {
    if (!item.path) continue;
    const auto placed = transform_canonical_path(item.path, compose(to_owner, item.world_matrix));
    if (!placed) continue;
    combined->elements.insert(combined->elements.end(), placed->elements.begin(), placed->elements.end());
    combined->bounds = united(combined->bounds, placed->bounds);
    combined->fill_rule = placed->fill_rule;
  }
  if (!combined->elements.empty()) return combined;
  if (frame.empty()) return nullptr;
  const Point corners[4] = {{frame.x, frame.y},
                            {frame.x + frame.width, frame.y},
                            {frame.x + frame.width, frame.y + frame.height},
                            {frame.x, frame.y + frame.height}};
  combined->elements.push_back(PathElement{PathVerb::move, {corners[0], {}, {}}});
  for (std::size_t corner = 1; corner < 4; ++corner)
    combined->elements.push_back(PathElement{PathVerb::line, {corners[corner], {}, {}}});
  combined->elements.push_back(PathElement{PathVerb::close, {}});
  combined->bounds = frame;
  return combined;
}

// The Viewer's geometry or value as outlines (graph_viewer_scene) placed like the object.
std::shared_ptr<const EvaluatedScene> viewer_outlines(const GraphEvaluation& graphs, const Uuid& node, const Uuid& tag,
                                                      const Uuid& viewer, const Uuid& owner, const Uuid& artboard,
                                                      AffineTransform node_matrix) {
  const auto found = std::ranges::find_if(graphs.viewers, [&](const GraphEvaluation::Inspection& entry) {
    return entry.graph == NodeGraphRef{node, tag} && entry.node == viewer;
  });
  if (found == graphs.viewers.end() || !found->value) return nullptr;
  auto preview = graph_viewer_scene(*found->value, owner);
  if (preview.items.empty()) return nullptr;
  for (auto& item : preview.items) {
    item.artboard_owner = artboard;
    item.world_matrix = compose(node_matrix, item.world_matrix);
    item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    update_appearance_visual_bounds(item);
  }
  return scene_of(std::move(preview.items));
}

bool same_trace_scene(const std::shared_ptr<const EvaluatedScene>& a, const std::shared_ptr<const EvaluatedScene>& b);

// Effects equal but for the identity of what each evaluation builds itself: compiled
// schedules and source scenes compare by content.
bool same_trace_effect(const EvaluatedEffect& a, const EvaluatedEffect& b) {
  const auto same_schedule = [](const auto& x, const auto& y) { return x == y || (x && y && *x == *y); };
  if (!same_schedule(a.fx_graph, b.fx_graph) || !same_schedule(a.fx_graph_input, b.fx_graph_input) ||
      !same_trace_scene(a.image_source_scene, b.image_source_scene))
    return false;
  auto left = a;
  left.fx_graph = b.fx_graph;
  left.fx_graph_input = b.fx_graph_input;
  left.image_source_scene = b.image_source_scene;
  return left == b;
}

bool same_trace_effects(std::span<const EvaluatedEffect> a, std::span<const EvaluatedEffect> b) {
  return std::ranges::equal(a, b, same_trace_effect);
}

// The same drawing: equal paths, placement, paint and FX.
bool same_trace_scene(const std::shared_ptr<const EvaluatedScene>& a, const std::shared_ptr<const EvaluatedScene>& b) {
  if (a == b) return true;
  if (!a || !b || !same_drawing(a->items, b->items)) return false;
  for (std::size_t index = 0; index < a->items.size(); ++index) {
    const auto left = a->items[index].style_program.view();
    const auto right = b->items[index].style_program.view();
    for (std::size_t style = 0; style < right.size(); ++style)
      if (!same_trace_effects(left[style].effects, right[style].effects)) return false;
  }
  return true;
}

// Another object `source` as an Image Trace's Object Image reads it: its items, without their FX
// for Original. Kept while it draws the same, so its image keeps its identity.
std::shared_ptr<const EvaluatedScene> traced_object_scene(const Uuid& trace, const Uuid& source,
                                                          const std::vector<DrawItem>& items, ObjectImageStage stage) {
  auto drawn = items;
  if (stage != ObjectImageStage::rendered)
    for (auto& item : drawn) {
      std::vector<EvaluatedStyleProgram> entries;
      for (const auto& style : item.style_program.view())
        entries.push_back(EvaluatedStyleProgram{style.tag, style.definition, style.entries, {}});
      item.style_program = std::move(entries);
      update_appearance_visual_bounds(item);
    }
  const auto key = trace.text() + ':' + source.text() + (stage == ObjectImageStage::rendered ? ":rendered" : ":original");
  auto& kept = kept_traced_objects[key];
  const auto same_effects = [&] {
    for (std::size_t index = 0; index < drawn.size(); ++index) {
      const auto a = kept.items[index].style_program.view();
      const auto b = drawn[index].style_program.view();
      for (std::size_t style = 0; style < b.size(); ++style)
        if (!same_trace_effects(a[style].effects, b[style].effects)) return false;
    }
    return true;
  };
  if (kept.scene && same_drawing(kept.items, drawn) && same_effects()) return kept.scene;
  bound(kept_traced_objects);
  auto& fresh = kept_traced_objects[key];
  fresh.scene = scene_of(drawn);
  fresh.items = std::move(drawn);
  return fresh.scene;
}

}  // namespace

bool same_graph_trace_item(const DrawItem& a, const DrawItem& b) {
  const auto left = a.style_program.view();
  const auto right = b.style_program.view();
  return a.local_bounds == b.local_bounds && left.size() == right.size() &&
         std::ranges::equal(left, right, [](const EvaluatedStyleProgram& x, const EvaluatedStyleProgram& y) {
           return same_trace_effects(x.effects, y.effects);
         });
}

namespace {

// The Fields wired into an FX node's sockets (MAT-012) are the same Fields. Every evaluation
// samples them from a new snapshot of its document, and a Field node builds its Field anew
// there (another target and other layer ids each time): the node names it. What the Fields
// do to the image is bound on the effect as parameter maps, which compare by content.
bool same_wired_field(const GraphField& kept, const GraphField& next) {
  if (!(kept.identity == next.identity)) return false;
  if (kept.identity.empty() && !(kept.target == next.target)) return false;
  return std::ranges::equal(kept.layers, next.layers, [](const FieldAssignment& a, FieldAssignment b) {
    b.field_id = a.field_id;
    b.id = a.id;
    b.parent_id = a.parent_id;
    return a == b;
  });
}

bool same_wired_fields(const EvaluatedEffect& a, const EvaluatedEffect& b) {
  return std::ranges::equal(a.graph_fields, b.graph_fields, [](const auto& kept, const auto& next) {
    if (kept.first != next.first || bool(kept.second) != bool(next.second)) return false;
    return kept.second == next.second || same_wired_field(*kept.second, *next.second);
  });
}

// same_trace_effect for the effects of a published capture, whose Fields are bound.
bool same_capture_effect(const EvaluatedEffect& a, const EvaluatedEffect& b) {
  if (!same_wired_fields(a, b)) return false;
  if (a.graph_fields == b.graph_fields) return same_trace_effect(a, b);
  auto kept = a;
  kept.graph_fields = b.graph_fields;
  return same_trace_effect(kept, b);
}

}  // namespace

bool same_material_channel_capture(const EvaluatedScene& left, const EvaluatedScene& right) {
  if (&left == &right) return true;
  if (!(left.artboard_bounds == right.artboard_bounds) || !(left.artboard_transform == right.artboard_transform) ||
      !(left.artboards == right.artboards) || !(left.paint_scopes == right.paint_scopes) ||
      left.items.size() != right.items.size())
    return false;
  const auto same_outline = [](const auto& a, const auto& b) { return a == b || (a && b && *a == *b); };
  for (std::size_t index = 0; index < left.items.size(); ++index) {
    const auto& kept = left.items.view()[index];
    const auto& next = right.items.view()[index];
    if (!same_outline(kept.path, next.path) || !same_outline(kept.local_clip_path, next.local_clip_path)) return false;
    const auto kept_styles = kept.style_program.view();
    const auto next_styles = next.style_program.view();
    if (kept_styles.size() != next_styles.size()) return false;
    for (std::size_t style = 0; style < kept_styles.size(); ++style) {
      const auto& a = kept_styles[style];
      const auto& b = next_styles[style];
      if (!(a.tag == b.tag) || !(a.definition == b.definition) || !(a.entries == b.entries) ||
          !std::ranges::equal(a.effects, b.effects, same_capture_effect))
        return false;
    }
    // The rest as the evaluator compares items, with the parts compared above set alike.
    auto aligned = next;
    aligned.style_program = kept.style_program;
    if (!same_draw_item_besides_outlines(kept, aligned)) return false;
  }
  return true;
}

std::optional<DrawItem> make_graph_trace_item(const Document& document, const Uuid& node, const Uuid& artboard,
                                              const AffineTransform& node_matrix, EvaluatedStyleProgram program,
                                              const GraphTraceSources& sources, std::string& error) {
  const auto to_owner = inverse(node_matrix);
  if (!to_owner) {
    error = "Image Trace requires an invertible graph-owner transform.";
    return std::nullopt;
  }
  Rect frame;
  for (auto& member : program.effects) {
    if (!object_graph_source_effect(member.type)) continue;
    member.image_source_scene.reset();
    member.image_source_to_owner = {};
    member.image_source_bounds = {};
    if (member.type == EffectType::rasterize) {
      // Drawn in the object's own space: the image is the same wherever the object is.
      if (const auto* authored = graph_appearance_member(document, node, member.effect))
        member.image_source_scene = rasterize_scene(sources.rasterized, *authored, member.effect, node, node, artboard, {}, kTraceScenes);
    } else if (member.type == EffectType::rasterize_attribute) {
      std::string unused;
      member.image_source_scene = rasterize_attribute_scene(sources.rasterized, document, node, member.effect, node,
                                                            artboard, {}, unused, kTraceScenes);
    } else if (!member.object_image_source || *member.object_image_source == node) {
      error = "Image Trace cannot read its own object's image: the traced geometry may change it.";
      return std::nullopt;
    } else {
      const auto* items = sources.objects ? sources.objects(*member.object_image_source, error) : nullptr;
      if (!items) {
        if (error.empty()) error = "Image Trace cannot draw the object its Object Image reads.";
        return std::nullopt;
      }
      member.image_source_scene = traced_object_scene(node, *member.object_image_source, *items, member.object_image.stage);
      member.image_source_to_owner = *to_owner;
    }
    if (member.image_source_scene) {
      member.image_source_bounds = owner_extent(*member.image_source_scene, member.image_source_to_owner);
      frame = united(frame, member.image_source_bounds);
    }
  }
  if (frame.empty()) {
    error = "Image Trace's image is empty: wire Rasterize or Object Image nodes into its Image input.";
    return std::nullopt;
  }
  DrawItem item;
  item.owner = node;
  item.artboard_owner = artboard;
  item.path = carrier_path({}, {}, {}, frame);
  item.member_index = 0;
  item.member_count = 1;
  item.local_bounds = frame;
  item.transformed_bounds = frame;
  program.entries = std::vector<EvaluatedAppearanceEntry>{};
  item.style_program = std::vector<EvaluatedStyleProgram>{std::move(program)};
  item.appearance_resolved = true;
  update_appearance_visual_bounds(item);
  return item;
}

bool make_graph_image_carrier(const Document& document, const Uuid& node, const Uuid& owner, const Uuid& artboard,
                              AffineTransform node_matrix, const GraphEvaluation& graphs, std::vector<DrawItem>& items,
                              std::optional<EvaluationWarning>& warning, const GraphChannelView* view) {
  if (!graph_image_graph(document, node)) return false;
  const auto to_owner = inverse(node_matrix);
  if (!to_owner) return false;
  DrawItem carrier;
  if (!items.empty()) {
    carrier = items.front();
  } else {
    carrier.owner = owner;
    carrier.source = owner != node ? node : Uuid{};
    carrier.artboard_owner = artboard;
    carrier.world_matrix = node_matrix;
    carrier.transform = decompose(node_matrix).value_or(TransformIntent{});
    carrier.path = std::make_shared<const CanonicalPath>();  // its outline is set below
    apply_appearance_program(document, node, carrier, &warning);
  }
  if (carrier.style_program.empty()) return false;
  auto styles = carrier.style_program.view();
  std::vector<EvaluatedStyleProgram> programs(styles.begin(), styles.end());
  // The canvas may show another output or the Viewer in the object's place (section 6.1).
  Uuid viewer_member;
  std::shared_ptr<const EvaluatedScene> viewer_scene;
  if (view && !view->main())
    if (auto channel = graph_channel_program(document, node, *view, &warning)) {
      viewer_member = channel->viewer_member;
      if (!viewer_member.empty()) viewer_scene = viewer_outlines(graphs, node, view->viewer_tag, viewer_member, owner,
                                                                 artboard, node_matrix);
      if (viewer_member.empty() || viewer_scene) programs.front() = std::move(channel->program);
      else viewer_member = {};
    }
  auto& graph = programs.front();
  // A channel render writes a Data output's numbers (section 11).
  if (view && view->values)
    for (auto& member : graph.effects)
      if (member.fx_graph && member.fx_graph->output_data && !member.fx_graph->output_values) {
        auto values = std::make_shared<EvaluatedFxGraph>(*member.fx_graph);
        values->output_values = true;
        member.fx_graph = std::move(values);
      }
  // The scenes Rasterize and Object Image draw; Object Image of another object is captured
  // with the other effect sources (mask_source_evaluation.inc).
  std::shared_ptr<const EvaluatedScene> original;
  Rect frame;
  const auto* authored_graph = graph_image_graph(document, node);
  for (auto& member : graph.effects) {
    // Field sockets (MAT-012): the Fields the graph evaluated for this FX node's parameters.
    member.graph_fields.clear();
    if (const auto* member_node = authored_graph ? graph_node(*authored_graph, member.effect) : nullptr)
      for (std::size_t port = kFxGraphMaxInputs; port < member_node->inputs.size(); ++port) {
        const auto field = graph_fx_field_socket(*member_node, port);
        if (field.empty()) continue;
        const auto found = graphs.fx_fields.find(graph_fx_field_key(node, member.effect, field));
        if (found != graphs.fx_fields.end()) member.graph_fields.emplace_back(std::string(field), found->second);
      }
    if (!object_graph_source_effect(member.type)) continue;
    member.image_source_scene.reset();
    member.image_source_to_owner = *to_owner;
    member.image_source_bounds = {};
    if (!viewer_member.empty() && member.effect == viewer_member) {
      member.image_source_scene = viewer_scene;
    } else if (member.type == EffectType::rasterize) {
      const auto* authored = graph_appearance_member(document, node, member.effect);
      if (authored) member.image_source_scene = rasterize_scene(graphs.rasterized, *authored, member.effect, node, owner, artboard, node_matrix);
    } else if (member.type == EffectType::rasterize_attribute) {
      std::string problem;
      member.image_source_scene = rasterize_attribute_scene(graphs.rasterized, document, node, member.effect, owner,
                                                            artboard, node_matrix, problem);
      if (!problem.empty()) {
        member.warning = problem;
        if (!warning) warning = EvaluationWarning{member.effect, problem, false};
      }
    } else if (!member.object_image_source || *member.object_image_source == node) {
      if (member.object_image.stage == ObjectImageStage::rendered) {
        member.enabled = false;
        member.warning = "Object Image cannot read the Rendered result of its own object";
        if (!warning) warning = EvaluationWarning{member.effect, *member.warning, false};
        continue;
      }
      if (!original) original = original_scene(node, items);
      member.image_source_scene = original;
    }
    if (member.image_source_scene) {
      member.image_source_bounds = owner_extent(*member.image_source_scene, *to_owner);
      frame = united(frame, member.image_source_bounds);
    }
  }
  // The carrier draws only the graph: its own fill and stroke are Object Image's to read.
  graph.entries = std::vector<EvaluatedAppearanceEntry>{};
  carrier.appearance_program = std::vector<EvaluatedAppearanceEntry>{};
  carrier.style_program = std::move(programs);
  carrier.path = carrier_path(items, node_matrix, *to_owner, frame);
  if (!carrier.path) return false;
  if (!(carrier.world_matrix == node_matrix)) {
    carrier.world_matrix = node_matrix;
    carrier.transform = decompose(node_matrix).value_or(TransformIntent{});
  }
  carrier.member_index = 0;
  carrier.member_count = 1;
  carrier.local_bounds = carrier.path->bounds;
  carrier.transformed_bounds = transformed_bounds(carrier.local_bounds, carrier.world_matrix);
  carrier.appearance_resolved = true;
  update_appearance_visual_bounds(carrier);
  items.clear();
  items.push_back(std::move(carrier));
  return true;
}

}  // namespace vecto::core
