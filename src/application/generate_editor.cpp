#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/null_display.hpp"
#include "point_generation_creation.hpp"
#include "creation_dispatch.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool descendant_or_self(const Document& document, Uuid node, const Uuid& root) {
  while (true) {
    if (node == root) return true;
    const auto parent = document.parent_of(node);
    if (!parent) return false;
    node = *parent;
  }
}

std::optional<Rect> evaluated_bounds(const Document& document,
                                     const RectangleEvaluator& evaluator,
                                     const std::vector<Uuid>& roots,
                                     AffineTransform world_to_frame) {
  Rect bounds{};
  bool first = true;
  for (const auto& item : evaluator.scene().items) {
    const bool selected = std::ranges::any_of(roots, [&](const Uuid& root) {
      return descendant_or_self(document, item.owner, root) ||
          (!item.source.text().empty() &&
           descendant_or_self(document, item.source, root));
    });
    if (!selected) continue;
    const Rect local = transformed_bounds(
        item.local_bounds, compose(world_to_frame, item.world_matrix));
    bounds = first ? local : united(bounds, local);
    first = false;
  }
  return first ? std::nullopt : std::optional<Rect>{bounds};
}

std::pair<TransformIntent, Point> fitted_frame(
    const Document& document, const RectangleEvaluator& evaluator,
    const std::vector<Uuid>& roots, AffineTransform parent_world) {
  TransformIntent transform;
  Point size{320.0, 240.0};
  const auto parent_inverse = inverse(parent_world);
  if (!parent_inverse) return {transform, size};
  const auto bounds = evaluated_bounds(document, evaluator, roots, *parent_inverse);
  if (!bounds) return {transform, size};
  transform.position = {bounds->x + bounds->width * 0.5,
                        bounds->y + bounds->height * 0.5};
  size = {std::max(1.0, bounds->width), std::max(1.0, bounds->height)};
  return {transform, size};
}

}  // namespace

ActionResult ColorCommands::stream_generated_color_rgb(std::string_view property, Color sampled) {
  if (!editor_.session_.transaction) return failure("color sampling requires an active transaction");
  if (!valid_color(sampled)) return failure("sampled color must be finite");
  if (property != kGeneratePrimaryColor && property != kGenerateSecondaryColor &&
      property != kGenerateTertiaryColor && property != "particle.color" && property != "speed_lines.color" &&
      property != "speed_lines.paper_color" && property != "speed_lines.end_color")
    return failure("not a generated role color");
  for (const auto& id : editor_.session_.transaction->captured_targets)
    if (!editor_.session_.document.contains_node(id)) return failure("captured color target disappeared");
  const auto targets = editor_.eligible_targets(property, editor_.session_.transaction->captured_targets);
  if (targets.empty()) return failure("no eligible generated color targets");
  std::vector<AnimationSample> colors;
  colors.reserve(targets.size());
  for (const auto& id : targets) {
    const auto value = animation_base_value(editor_.session.evaluated_document(), id, property);
    if (!value || !std::holds_alternative<Color>(*value)) return failure("Generated color is unavailable");
    auto next = sampled;
    next.alpha = std::get<Color>(*value).alpha;
    colors.push_back({{}, id, std::string(property), next});
  }
  return edit_color_values(colors, "Generated Color");
}

ActionResult CreationCommands::create_cloner(CreationMode mode) {
  return create_generate(GenerateModifierKind::cloner, mode);
}

ActionResult CreationCommands::create_connect_nearest(CreationMode mode) {
  return create_generate(GenerateModifierKind::connect_nearest, mode);
}

ActionResult CreationCommands::create_generate(GenerateModifierKind kind, CreationMode mode, bool particle_starter) {
  if (!editor_.session_.document_open) return failure("cannot create in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("cannot create a Generate modifier during an active edit");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  // Speed Lines fill the artboard by default; Alt still wraps a guide path.
  mode = creation_dispatch::resolve_mode(mode, !roots.empty(),
      kind == GenerateModifierKind::maze_solution ? CreationMode::sibling :
      kind == GenerateModifierKind::speed_lines ? CreationMode::normal : CreationMode::parent);
  const auto* active = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!active) return failure("the active artboard no longer exists");
  creation_dispatch::CreatedNodes nodes{
      creation_dispatch::primary_root(candidate, roots, editor_.session_.selection.primary)};

  if (mode == CreationMode::child) {
    for (const auto& root : roots) {
      if (!candidate.children_of(root) ||
          candidate.effective_lock(root, LockScope::hierarchy))
        return failure("every selected node must be an unlocked geometry host");
    }
  }
  const auto dispatched = creation_dispatch::dispatch(mode, roots, nodes,
      [&](Uuid& id) {
    TransformIntent transform;
    transform.position = {active->width * 0.5, active->height * 0.5};
    id = candidate.create_generate_modifier(kind,
        {active->id, std::nullopt, active->children.size()}, transform,
        {active->width, active->height});
    return id.text().empty() ? failure("root Generate creation target is invalid") : success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* board = candidate.owning_artboard(root);
    const auto* children = candidate.children_of(root);
    const auto world = candidate.world_matrix(root);
    if (!board || !children || !world) return failure("Generate host became unavailable");
    const auto [transform, size] = fitted_frame(candidate, editor_.evaluation_.evaluator(), {root}, *world);
    id = candidate.create_generate_modifier(
        kind, {board->id, root, children->size()}, transform, size);
    return id.text().empty() ? failure("child Generate creation failed atomically") : success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto parent = candidate.parent_of(root);
    const auto* board = candidate.owning_artboard(root);
    const auto* siblings = parent ? candidate.children_of(*parent)
                                  : board ? &board->children : nullptr;
    if (!board || !siblings || candidate.effective_lock(root, LockScope::hierarchy) ||
        (parent && candidate.effective_lock(*parent, LockScope::hierarchy)))
      return failure("sibling Generate target is locked or unavailable");
    const auto found = std::ranges::find(*siblings, root);
    if (found == siblings->end()) return failure("sibling Generate target became unavailable");
    AffineTransform parent_world = affine_from(board->transform);
    if (parent) {
      const auto matrix = candidate.world_matrix(*parent);
      if (!matrix) return failure("sibling parent transform became unavailable");
      parent_world = *matrix;
    }
    const auto [transform, size] = fitted_frame(candidate, editor_.evaluation_.evaluator(), {root}, parent_world);
    id = candidate.create_generate_modifier(kind,
        {board->id, parent, static_cast<std::size_t>(found - siblings->begin()) + 1},
        transform, size);
    return id.text().empty() ? failure("sibling Generate creation failed atomically") : success();
  }, [&](Uuid& wrapper) {
    const auto* board = candidate.owning_artboard(roots.front());
    if (!board) return failure("selection has no owning artboard");
    for (const auto& root : roots) {
      const auto* owner = candidate.owning_artboard(root);
      if (!owner || owner->id != board->id)
        return failure("a Generate wrapper cannot span artboards");
      if (candidate.effective_lock(root, LockScope::hierarchy))
        return failure("hierarchy is locked");
    }
    std::optional<Uuid> parent = candidate.parent_of(roots.front());
    if (!std::ranges::all_of(roots, [&](const Uuid& root) {
          return candidate.parent_of(root) == parent;
        })) parent.reset();
    const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
    std::size_t insertion = siblings->size();
    for (const auto& root : roots) {
      const auto found = std::ranges::find(*siblings, root);
      if (found != siblings->end()) insertion = std::min(insertion,
          static_cast<std::size_t>(found - siblings->begin()));
    }
    AffineTransform parent_world = affine_from(board->transform);
    if (parent) {
      const auto matrix = candidate.world_matrix(*parent);
      if (!matrix) return failure("wrapper parent transform became unavailable");
      parent_world = *matrix;
    }
    const auto [transform, size] = fitted_frame(candidate, editor_.evaluation_.evaluator(), roots, parent_world);
    wrapper = candidate.create_generate_modifier(
        kind, {board->id, parent, insertion}, transform, size);
    if (wrapper.text().empty() ||
        !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, wrapper, 0}, true))
      return failure("Generate wrapper creation failed atomically");
    return success();
  });
  if (!dispatched.ok) return dispatched;
  const auto& created = nodes.ids;

  if (kind == GenerateModifierKind::particle_system) for (const auto& id : created) {
    auto value = *candidate.find_generate_modifier(id);
    value.particles.emitters = value.children;
    if (!candidate.replace_generate_modifier(id, value)) return failure("Particle emitter initialization failed");
    if (particle_starter && !candidate.replace_node_graphs(id, {particle_starter_graph(value.particles)}))
      return failure("Particle starter graph initialization failed");
  }

  if(clones_child_sources(kind))for(const auto& id:created) {
    auto value=*candidate.find_generate_modifier(id);initialize_point_region(value,candidate,editor_.session_.selection.primary);
    value.cloner_area_shape=ClonerAreaShape::none;
    if (kind == GenerateModifierKind::automata) { value.cloner_grid_count_x = 16; value.cloner_grid_count_y = 16; }
    if(!candidate.replace_generate_modifier(id,value))return failure("Cloner region initialization failed");
  }
  if (kind == GenerateModifierKind::circle_packing && mode == CreationMode::parent && roots.size() == 1) {
    auto value = *candidate.find_generate_modifier(created.front());
    value.circle_packing.target = roots.front();
    if (!candidate.replace_generate_modifier(value.id, value)) return failure("Circle Packer target initialization failed");
  }
  if (kind == GenerateModifierKind::point_loom && !roots.empty()) {
    // Nulls carry no Point IDs, so a selection of Nulls (including Null rigs
    // made only of Nulls) starts in Pivots mode. Groups holding artwork keep Point IDs.
    const auto only_nulls = [&](auto&& self, const Uuid& id) -> bool {
      const auto* group = candidate.find_group(id);
      if (!group || !plain_null(*group)) return false;
      const auto* children = candidate.children_of(id);
      return !children || std::ranges::all_of(*children, [&](const Uuid& child) { return self(self, child); });
    };
    if (std::ranges::all_of(roots, [&](const Uuid& root) { return only_nulls(only_nulls, root); }))
      for (const auto& id : created) {
        auto value = *candidate.find_generate_modifier(id);
        value.loom_connection = LoomConnection::pivots;
        if (!candidate.replace_generate_modifier(id, value)) return failure("Point Loom connection initialization failed");
      }
  }
  if (kind == GenerateModifierKind::speed_lines) for (const auto& id : created) {
    // A wrapped (or nested) child is the guide: start with streaks along it.
    auto value = *candidate.find_generate_modifier(id);
    if (value.children.empty()) continue;
    value.speed_lines.lines.layout = SpeedLinesLayout::path;
    if (!candidate.replace_generate_modifier(id, value)) return failure("Speed Lines guide initialization failed");
  }
  if (kind == GenerateModifierKind::maze) for (const auto& id:created) {
    auto value=*candidate.find_generate_modifier(id);
    if (value.children.empty()) continue;
    value.maze.layout=MazeLayout::input_cells;
    if (!candidate.replace_generate_modifier(id,value)) return failure("Maze layout initialization failed");
  }
  if (kind == GenerateModifierKind::maze_solution) {
    for (std::size_t i=0; i<created.size(); ++i) {
      auto value = *candidate.find_generate_modifier(created[i]);
      value.transform = {};
      const auto* source = mode==CreationMode::sibling ? candidate.find_generate_modifier(roots[i]) : nullptr;
      if (source && source->kind==GenerateModifierKind::maze) value.maze.solution_source=source->id;
      if (!candidate.replace_generate_modifier(value.id, value)) return failure("Maze Solution initialization failed");
    }
  }
  editor_.session_.document = std::move(candidate);
  creation_dispatch::select_created(editor_.session_.selection, nodes);
  editor_.evaluate();
  editor_.push_history("Create " + std::string(generate_modifier_kind_name(kind)), before);
  return success();
}

}  // namespace vecto::core
