#include "layer_3d_capture.hpp"
#include "layer_3d_evaluation.hpp"
#include "layer_3d_occurrences.hpp"

#include "vecto/core/document_intents.hpp"
#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <stdexcept>
#include <tuple>
#include <unordered_set>

namespace vecto::core {
namespace {
using Op = Layer3DPaintOperation;
using Program = std::vector<Layer3DPaintCommand>;

bool contains(const Document& document, const Uuid& ancestor, const Uuid& node) {
  std::unordered_set<Uuid> visited;
  for (auto owner = std::optional{node}; owner && visited.insert(*owner).second; owner = document.parent_of(*owner))
    if (*owner == ancestor) return true;
  return false;
}
void pair_events(Program& program) {
  std::vector<std::size_t> stack;
  for (std::size_t i = 0; i < program.size(); ++i) {
    auto& command = program[i];
    if (command.operation == Op::enter_scope) stack.push_back(i);
    else if (command.operation == Op::leave_scope) {
      if (stack.empty() || program[stack.back()].index != command.index)
        throw std::invalid_argument("Unbalanced captured 3D Layer events");
      command.matching = stack.back();
      program[stack.back()].matching = i;
      stack.pop_back();
    } else command.matching = kLayer3DNoIndex;
  }
  if (!stack.empty()) throw std::invalid_argument("Unclosed captured 3D Layer events");
}
bool retained(const std::vector<std::optional<std::size_t>>& map, std::size_t index) {
  return index < map.size() && map[index].has_value();
}
auto revision_values(const Layer3DRevisions& value) {
  return std::tie(value.membership, value.geometry, value.transport, value.artwork,
                  value.composition, value.sampling, value.post_appearance, value.primary_routing, value.body_appearance);
}
}  // namespace

void publish_layer_3d_capture(const Document& document, EvaluatedScene& scene,
                             std::span<const Uuid> roots, const Uuid* excluded, const Document* authored) {
  const auto& original = authored ? *authored : document;
  if (document.layers_3d.all().empty() && original.layers_3d.all().empty()) return;
  const auto support = inspect_layer_3d_support(original);
  auto scoped = document;
  // Source evaluation begins at each capture root, bypassing ancestor visibility.
  // Keep their transforms for placement, but do not let those ancestors hide a
  // complete captured layer during the publication walk.
  for (const auto& root : roots)
    for (auto parent = document.parent_of(root); parent; parent = document.parent_of(*parent))
      if (auto* object = scoped.mutable_object_of(*parent)) {
        object->visibility = Visibility::on; object->enabled = true;
      }
  // Actual evaluated records include referenced sources outside the authored
  // capture subtree. Only an explicitly excluded descendant makes a boundary
  // partial; omitted ancestors never contributed a boundary in the first place.
  if (excluded) {
    EvaluatedOccurrences retained;
    std::vector<bool> boundaries;
    for (auto& record : scene.occurrences) {
      if (const auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
        boundaries.push_back(!contains(document, boundary->context.intent_owner, *excluded));
        if (!boundaries.back()) continue;
      } else if (std::holds_alternative<EvaluatedLayerEnd>(record)) {
        const bool keep = boundaries.back(); boundaries.pop_back();
        if (!keep) continue;
      }
      retained.push_back(std::move(record));
    }
    scene.occurrences = std::move(retained);
  }
  prepare_layer_3d_scopes(scoped, scene);
  // prepare() supplies enclosing appearance for ordinary scenes. Capturing a
  // subtree starts at its root, so appearance belonging to its ancestors is absent.
  std::erase_if(scene.paint_scopes, [&](const auto& scope) {
    return std::ranges::any_of(roots, [&](const auto& root) {
      return scope.owner != root && contains(document, scope.owner, root);
    }) && std::ranges::none_of(roots, [&](const auto& root) {
      return contains(document, root, scope.owner);
    });
  });
  for (auto& record : scene.occurrences) if (auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
    const auto found = std::ranges::find_if(scene.paint_scopes, [&](const auto& scope) {
      return !scope.filter_layer && scope.owner == boundary->context.intent_owner && scope.occurrence == boundary->context.occurrence;
    });
    if (found == scene.paint_scopes.end()) throw std::logic_error("Captured layer has no boundary scope");
    boundary->paint_scope = static_cast<std::size_t>(found - scene.paint_scopes.begin());
  }
  publish_layer_3d_scene(scoped, scene, support);
}

std::vector<std::size_t> layer_3d_capture_scopes(const EvaluatedScene& scene, std::size_t root_scope) {
  std::vector<std::size_t> result;
  if (!scene.layers_3d) {
    const auto& root = scene.paint_scopes.at(root_scope);
    for (std::size_t i = root_scope + 1; i < scene.paint_scopes.size(); ++i) {
      const auto& nested = scene.paint_scopes[i];
      if (nested.begin >= root.end) break;
      if (nested.begin >= root.begin && nested.end <= root.end) result.push_back(i);
    }
    return result;
  }
  bool inside{}, finished{};
  std::unordered_set<std::size_t> visiting;
  const auto visit = [&](auto&& self, const Program& program) -> void {
    for (const auto& command : program) {
      if (finished) return;
      if (command.operation == Op::enter_scope) {
        if (command.index == root_scope) inside = true;
        else if (inside) result.push_back(command.index);
      } else if (command.operation == Op::leave_scope && command.index == root_scope) {
        inside = false; finished = true;
      } else if (command.operation == Op::draw_layer) {
        if (command.index >= scene.layers_3d->layers.size() || !visiting.insert(command.index).second)
          throw std::invalid_argument("Invalid captured 3D Layer nesting");
        self(self, scene.layers_3d->layers[command.index].body_program);
        visiting.erase(command.index);
      }
    }
  };
  visit(visit, scene.layers_3d->outer_program);
  std::ranges::sort(result);
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

void remap_layer_3d_capture(const EvaluatedScene& source, EvaluatedScene& capture,
                           const Layer3DSceneRemap& remap) {
  capture.occurrences = source.occurrences;
  remap_evaluated_occurrences(capture.occurrences, remap);
  if (!source.layers_3d) return;
  const auto& original = *source.layers_3d;
  std::vector<std::optional<std::size_t>> layers(original.layers.size());
  std::vector<std::optional<bool>> complete(original.layers.size());
  std::unordered_set<std::size_t> visiting;
  const auto whole = [&](auto&& self, std::size_t index) -> bool {
    if (index >= original.layers.size()) throw std::invalid_argument("Invalid captured layer index");
    if (complete[index]) return *complete[index];
    if (!visiting.insert(index).second) throw std::invalid_argument("Cyclic captured layer nesting");
    const auto& layer = original.layers[index];
    bool keep = retained(remap.paint_scopes, layer.boundary_scope) &&
        std::ranges::find(remap.retained_artboards, layer.key.artboard) != remap.retained_artboards.end();
    for (const auto& participant : layer.participants)
      for (const auto item : participant.items) keep &= retained(remap.items, item);
    for (const auto& region : layer.regions) {
      for (const auto item : region.original_items) keep &= retained(remap.items, item);
      if (region.receiver_prefix.accumulator_scope != kLayer3DNoIndex)
        keep &= retained(remap.paint_scopes, region.receiver_prefix.accumulator_scope);
    }
    for (const auto& command : layer.body_program) {
      if (command.operation == Op::enter_scope || command.operation == Op::leave_scope)
        keep &= retained(remap.paint_scopes, command.index);
      else if (command.operation == Op::draw_item) keep &= retained(remap.items, command.index);
      else if (command.operation == Op::draw_layer) keep &= self(self, command.index);
    }
    visiting.erase(index); complete[index] = keep;
    return keep;
  };
  Layer3DScene filtered;
  filtered.support = original.support;
  for (std::size_t i = 0; i < original.layers.size(); ++i) {
    if (!whole(whole, i)) continue;
    layers[i] = filtered.layers.size();
    filtered.layers.push_back(original.layers[i]);
  }
  const auto program = [&](auto&& self, const Program& input, Program& output,
                           const Layer3DScope* flattened = nullptr) -> void {
    for (auto command : input) {
      if (command.operation == Op::draw_layer) {
        if (command.index >= layers.size()) throw std::invalid_argument("Invalid captured layer command");
        if (!layers[command.index]) {
          const auto& removed = original.layers[command.index];
          self(self, removed.body_program, output, &removed);
          continue;
        }
        command.index = *layers[command.index];
      } else if (flattened && command.operation == Op::replace_region) {
        for (const auto item : flattened->regions.at(command.index).original_items)
          output.push_back({Op::draw_item, item});
        continue;
      }
      output.push_back(command);
    }
  };
  for (auto& layer : filtered.layers) {
    if (layer.parent_layer && !find_layer_3d(filtered, *layer.parent_layer)) layer.parent_layer.reset();
    Program body; program(program, layer.body_program, body);
    pair_events(body); layer.body_program = std::move(body);
  }
  program(program, original.outer_program, filtered.outer_program);
  pair_events(filtered.outer_program);
  capture.layers_3d = remap_layer_3d_scene(filtered, remap);
}

bool same_layer_3d_capture(const EvaluatedScene& a, const EvaluatedScene& b) {
  if (a.layers_3d == b.layers_3d) return true;
  if (!a.layers_3d || !b.layers_3d) return false;
  const auto& left = *a.layers_3d; const auto& right = *b.layers_3d;
  const auto& x = left.support; const auto& y = right.support;
  if (std::tie(x.authored_layer_count, x.multiple, x.nested, x.instanced, x.unowned_participants, x.offending_owners) !=
      std::tie(y.authored_layer_count, y.multiple, y.nested, y.instanced, y.unowned_participants, y.offending_owners)) return false;
  const auto equal_program = [](const Program& first, const Program& second) {
    return std::ranges::equal(first, second, [](const auto& l, const auto& r) {
      return l.operation == r.operation && l.index == r.index && l.matching == r.matching;
    });
  };
  return equal_program(left.outer_program, right.outer_program) &&
      std::ranges::equal(left.layers, right.layers, [&](const auto& l, const auto& r) {
        return l.key == r.key && l.parent_layer == r.parent_layer && l.boundary_scope == r.boundary_scope &&
            l.settings == r.settings && revision_values(l.revisions) == revision_values(r.revisions) &&
            equal_program(l.body_program, r.body_program);
      });
}
}  // namespace vecto::core
