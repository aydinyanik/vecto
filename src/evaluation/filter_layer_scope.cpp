#include "filter_layer_scope.hpp"
#include "vecto/core/evaluator.hpp"
#include "transition_group_evaluation.hpp"
#include "pattern_evaluation.hpp"
#include "layer_3d_evaluation.hpp"
#include "mask_object_evaluation.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <algorithm>

namespace vecto::core {
namespace {
std::vector<Uuid> postorder(const Document& document) {
  std::vector<Uuid> nodes;
  const auto visit = [&](auto&& self, const Uuid& id) -> void {
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
    nodes.push_back(id);
  };
  for (const auto& board : document.artboards())
    for (const auto& child : board.children) visit(visit, child);
  return nodes;
}
std::unordered_map<Uuid, std::size_t> ranks(const std::vector<Uuid>& nodes) {
  std::unordered_map<Uuid, std::size_t> order;
  order.reserve(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) order.emplace(nodes[i], (nodes.size() - 1 - i) * 4);
  return order;
}
bool descendant(const Document& document, Uuid id, const Uuid& root) {
  for (std::optional<Uuid> cursor{id}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}
bool has_effects(const DrawItem& program) {
  return std::ranges::any_of(program.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& effect) {
      return effect.enabled && effect.type != EffectType::unknown;
    });
  });
}
}  // namespace

std::unordered_map<Uuid, std::size_t> paint_scope_ranks(const Document& document) {
  return ranks(postorder(document));
}
struct FilterLayerScopePlan::State final {
  struct Layer final {
    Uuid owner;
    DrawItem program;
    std::vector<Uuid> roots;
  };
  std::unordered_map<Uuid, std::size_t> order;
  std::vector<Layer> layers;
};

FilterLayerScopePlan::FilterLayerScopePlan(const Document& document, std::optional<EvaluationWarning>& warning)
    : state_(std::make_unique<State>()) {
  const auto nodes = postorder(document);
  state_->order = ranks(nodes);
  std::unordered_map<Uuid, std::size_t> starts;
  const auto layer_context = [&](const Uuid& id) {
    if (enclosing_layer_3d(document, id)) return true;
    for (const auto& layer : document.layers_3d.all())
      for (auto parent = document.parent_of(layer.owner); parent; parent = document.parent_of(*parent))
        if (*parent == id) return true;
    return false;
  };
  const auto visible = [&](const Uuid& id) {
    for (std::optional<Uuid> cursor{id}; cursor; cursor = document.parent_of(*cursor))
      if (document.visibility_of(*cursor) == Visibility::off) return false;
    return true;
  };
  for (const auto& id : nodes) {
    // A root Mask masks everything behind it, like an FX Layer reaching all earlier siblings.
    if (const auto* mask = document.parent_of(id) ? nullptr : document.masks.find(id)) {
      const auto* board = document.owning_artboard(id);
      if (!board || !mask->enabled || !visible(id)) continue;
      const auto found = std::ranges::find(board->children, id);
      if (found == board->children.end()) continue;
      DrawItem program;
      program.owner = program.source = id;
      append_mask_object_program(document, std::nullopt, *mask, program.style_program.edit(), &warning);
      if (!has_effects(program)) continue;
      std::vector<Uuid> roots(board->children.begin(), found + 1);
      starts.emplace(id, 0);
      state_->layers.push_back({id, std::move(program), std::move(roots)});
      continue;
    }
    const auto* group = document.find_group(id);
    const auto* blend = document.find_blend(id);
    if (!(group && (group->filter_layer || group->pattern || group_has_composite_effects(document, id) || layer_context(id))) &&
        !(blend && blend->combine_effects) && !generator_has_output_mask(document, id)) continue;
    if (!document.object_of(id)->enabled || !visible(id)) continue;
    DrawItem program;
    program.owner = program.source = id;
    apply_appearance_program(document, id, program, &warning);
    for (auto& style : program.style_program) style.entries.clear();
    if (!has_effects(program)) continue;
    std::vector<Uuid> roots{id};
    if (group && group->filter_layer) {
      const auto parent = document.parent_of(id);
      const auto* board = document.owning_artboard(id);
      const auto* siblings = parent ? document.children_of(*parent) : board ? &board->children : nullptr;
      if (!siblings) continue;
      const auto found = std::ranges::find(*siblings, id);
      if (found == siblings->end()) continue;
      const auto self = static_cast<std::size_t>(found - siblings->begin());
      auto start = group->filter_layer_reach < 0 ? 0 : self - std::min(self, static_cast<std::size_t>(group->filter_layer_reach));
      // Whole earlier FX results are atomic inputs. Each extension moves left,
      // and already resolved starts include their own transitive dependencies.
      for (auto i = self; i > start;) {
        const auto inner = starts.find((*siblings)[--i]);
        if (inner != starts.end()) start = std::min(start, inner->second);
      }
      starts.emplace(id, start);
      roots.assign(siblings->begin() + static_cast<std::ptrdiff_t>(start), found + 1);
    }
    state_->layers.push_back({id, std::move(program), std::move(roots)});
  }
}
FilterLayerScopePlan::~FilterLayerScopePlan() = default;
std::vector<Uuid> FilterLayerScopePlan::roots(const Uuid& owner) const {
  for (const auto& layer : state_->layers) if (layer.owner == owner) return layer.roots;
  return {owner};
}

// Paint programs never change source geometry or hierarchy intent.
void build_filter_layer_scopes(const EvalContext& eval, const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>& warning, const EvaluatedScene* previous,
    EffectFieldMapCache* field_maps, FilterLayerScopePlan* prepared) {
  const bool patterns = document_has_patterns(document);
  const bool scope_effects = !document.masks.all().empty() ||
      std::ranges::any_of(document.appearance.style_definitions(), [](const auto& definition) {
    return std::ranges::any_of(definition.effects, [](const auto& effect) {
      return effect.type == EffectType::transition || effect.type == EffectType::mask;
    });
  });
  if (!scope_effects && !patterns && document.layers_3d.all().empty() && std::ranges::none_of(document.groups(), [&](const GroupIntent& group) {
        return group.filter_layer.has_value() || group_has_composite_effects(document, group.id);
      }) && std::ranges::none_of(document.blends(), [&](const BlendIntent& blend) {
        return blend.combine_effects && group_has_composite_effects(document, blend.id);
      })) return;
  const auto local = prepared ? nullptr : std::make_unique<FilterLayerScopePlan>(document, warning);
  auto& plan = *(prepared ? prepared : local.get())->state_;
  auto& order = plan.order;
  const auto descendant = [&](const Uuid& id, const Uuid& root) { return core::descendant(document, id, root); };
  // Postorder: descendants and preceding siblings run before the outer layer.
  // Per Object therefore sees each inner Combined result as one input.
  for (auto& layer : plan.layers) {
    const auto& group = *document.object_of(layer.owner);
    const auto* group_intent = document.find_group(group.id);
    const bool per_object = group_intent && group_intent->filter_layer == FilterLayerMode::per_object;
    auto& program = layer.program;
#include "generator_mask_scope.inc"
    if (!has_effects(program)) continue;
    bind_path_blur_sources(eval, document, program, scene.quality, &warning);
    const auto member = [&](const DrawItem& item) {
      return std::ranges::any_of(layer.roots, [&](const Uuid& root) {
        return descendant(item.owner, root) || descendant(item.source, root);
      });
    };
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    for (std::size_t begin = 0; begin < scene.items.size();) {
      if (!member(scene.items[begin])) { ++begin; continue; }
      std::size_t end = begin + 1;
      if (!per_object) {
        while (end < scene.items.size() && member(scene.items[end])) ++end;
      } else {
        const auto blend = scene.items[begin].continuous_blend_owner;
        if (blend) while (end < scene.items.size() &&
                         scene.items[end].continuous_blend_owner == blend && member(scene.items[end])) ++end;
        for (const auto& scope : scene.paint_scopes)
          if (scope.filter_layer && scope.begin == begin) end = std::max(end, scope.end);
      }
      ranges.emplace_back(begin, end);
      begin = end;
    }
    // Image bodies participate even when their branch has no vector items.
    if (ranges.empty() && std::ranges::any_of(scene.occurrences, [&](const auto& record) {
          const auto* paint = std::get_if<Layer3DPaintCommand>(&record);
          return paint && paint->particles && std::ranges::any_of(layer.roots, [&](const auto& root) {
            return descendant(paint->particles->owner, root);
          });
        })) ranges.emplace_back(scene.items.size(), scene.items.size());
    for (const auto& [begin, end] : ranges) {
      EvaluatedPaintScope scope;
      scope.owner = group.id; scope.begin = begin; scope.end = end;
      scope.order = order[group.id];
      scope.filter_layer = true;
      scope.reaches_artwork = group_intent && group_intent->filter_layer.has_value();
      scope.filters = program.style_program;
      for (auto& style : scope.filters)
        for (auto& effect : style.effects) {
          if (effect.type == EffectType::noise || effect.type == EffectType::noise_deform || effect.type == EffectType::transition || effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed ||
              is_grid_simulation(effect.type))
            effect.noise_object_mapping = inverse(document.world_matrix(group.id).value_or(AffineTransform{}));
          if (effect.type == EffectType::dither && effect.dither.space == DitherSpace::layer)
            effect.dither_layer_mapping = inverse(document.world_matrix(group.id).value_or(AffineTransform{}));
        }
      if (per_object && begin < end) {
        // Scope rasters are world-space, unlike ordinary local-space effects.
        // Preserve the occurrence matrix (including generated instances), not
        // the source document object's matrix, for each visible input.
        auto object_world = scene.items[begin].world_matrix;
        if (const auto blend = scene.items[begin].continuous_blend_owner)
          object_world = document.world_matrix(*blend).value_or(object_world);
        // An inner Combined result is one input, with its own layer coordinates.
        const EvaluatedPaintScope* combined_input = nullptr;
        for (const auto& nested : scene.paint_scopes) {
          const auto* owner = document.find_group(nested.owner);
          if (nested.filter_layer && nested.begin == begin && nested.end == end &&
              owner && owner->filter_layer == FilterLayerMode::combined &&
              (!combined_input || nested.order < combined_input->order))
            combined_input = &nested;
        }
        if (combined_input)
          object_world = document.world_matrix(combined_input->owner).value_or(object_world);
        for (auto& style : scope.filters)
          for (auto& effect : style.effects) {
            if (effect.type == EffectType::noise || effect.type == EffectType::noise_deform || effect.type == EffectType::transition || effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed ||
              is_grid_simulation(effect.type))
              effect.noise_object_mapping = inverse(object_world);
            if (effect.type == EffectType::film_grain &&
                effect.film_grain_mapping == FilmGrainMapping::object)
              effect.film_grain_object_mapping = inverse(object_world);
            if (effect.type == EffectType::dither && effect.dither.space == DitherSpace::layer)
              effect.dither_layer_mapping = inverse(object_world);
          }
      }
      scene.paint_scopes.push_back(std::move(scope));
    }
  }
  if (patterns) append_pattern_scopes(document, scene, order);
  if (scene.paint_scopes.empty()) return;
  scene.paint_identity = std::make_shared<const std::uint8_t>(0);
  // Integrate existing Group/object isolation without applying opacity twice.
  for (std::size_t index = 0; index < scene.items.size(); ++index) {
    for (const auto& composite : scene.items[index].composite_scopes) {
      auto existing = std::ranges::find_if(scene.paint_scopes, [&](const auto& scope) {
        return !scope.filter_layer && !scope.pattern && scope.owner == composite.object && scope.end == index &&
            scope.opacity == composite.opacity && scope.blend_mode == composite.blend_mode &&
            scope.linear_blend == composite.linear_blend &&
            scope.clip == composite.clip && scope.clip_to_world == composite.clip_to_world &&
            scope.shape_clip == composite.shape_clip;
      });
      if (existing != scene.paint_scopes.end()) { existing->end = index + 1; continue; }
      EvaluatedPaintScope scope;
      scope.owner = composite.object; scope.begin = index; scope.end = index + 1;
      scope.order = order[composite.object] + 1;
      scope.opacity = composite.opacity; scope.blend_mode = composite.blend_mode;
      scope.linear_blend = composite.linear_blend;
      scope.clip = composite.clip; scope.clip_to_world = composite.clip_to_world;
      scope.shape_clip = composite.shape_clip;
      scene.paint_scopes.push_back(std::move(scope));
    }
  }
  std::ranges::sort(scene.paint_scopes, [](const auto& a, const auto& b) {
    if (a.begin != b.begin) return a.begin < b.begin;
    if (a.end != b.end) return a.end > b.end;
    return a.order < b.order;
  });
  // Evaluate bounds from inner to outer, including expanding filters below.
  for (std::size_t index = scene.paint_scopes.size(); index-- > 0;) {
    auto& scope = scene.paint_scopes[index];
    std::optional<Rect> input;
    const auto add = [&](Rect bounds) { input = input ? united(*input, bounds) : bounds; };
    for (std::size_t item = scope.begin; item < scope.end; ++item)
      add(scene.items[item].visual_bounds);
    for (const auto& record : scene.occurrences) {
      const auto* paint = std::get_if<Layer3DPaintCommand>(&record);
      if (!paint || !paint->particles || !descendant(paint->particles->owner, scope.owner)) continue;
      const auto& body = *paint->particles;
      add(transformed_bounds(Rect{0, 0, body.camera.width, body.camera.height}, body.board_to_world));
    }
    for (std::size_t child = index + 1; child < scene.paint_scopes.size(); ++child) {
      const auto& nested = scene.paint_scopes[child];
      if (nested.begin >= scope.end) break;
      if (nested.begin >= scope.begin && nested.end <= scope.end) add(nested.visual_bounds);
    }
    scope.input_bounds = input.value_or(Rect{});
    bind_effect_fields(eval, document, scope, scene.quality, false, field_maps);
    if (scope.pattern) finish_pattern_scope(document, scene, index, previous);
  }
}
} // namespace vecto::core
