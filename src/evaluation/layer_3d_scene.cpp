#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/layer_3d_scene.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>
#include <unordered_map>
#include <utility>

namespace vecto::core {
namespace {
using Operation = Layer3DPaintOperation;
using IndexMap = std::vector<std::optional<std::size_t>>;

bool finite_bounds(Rect bounds) {
  return std::isfinite(bounds.x) && std::isfinite(bounds.y) && std::isfinite(bounds.width) &&
         std::isfinite(bounds.height) && bounds.width >= 0 && bounds.height >= 0;
}

bool unique_indices(const std::vector<std::size_t>& indices) {
  std::unordered_set<std::size_t> seen;
  for (const auto index : indices) if (!seen.insert(index).second) return false;
  return true;
}

std::optional<std::size_t> mapped(const IndexMap& map, std::size_t index) {
  if (index >= map.size()) throw std::invalid_argument("Incomplete 3D Layer scene remap");
  return map[index];
}

std::size_t required(const IndexMap& map, std::size_t index) {
  const auto result = mapped(map, index);
  if (!result) throw std::invalid_argument("Removed a required 3D Layer boundary or prefix accumulator");
  return *result;
}

void check_map(const IndexMap& map) {
  std::unordered_set<std::size_t> destinations;
  for (const auto index : map)
    if (index && (*index == kLayer3DNoIndex || !destinations.insert(*index).second))
      throw std::invalid_argument("Invalid 3D Layer scene remap destination");
}

void remap_indices(std::vector<std::size_t>& indices, const IndexMap& map) {
  std::vector<std::size_t> result;
  result.reserve(indices.size());
  for (const auto index : indices) if (const auto next = mapped(map, index)) result.push_back(*next);
  indices = std::move(result);
}

// Returns the exclusive old-prefix -> new-prefix map. Equal item offsets never
// reorder events: only explicit removed references eliminate a command.
std::vector<std::size_t> remap_program(std::vector<Layer3DPaintCommand>& program,
                                     const Layer3DSceneRemap& remap, const IndexMap& layers) {
  IndexMap events(program.size());
  std::vector<std::size_t> prefixes(program.size() + 1);
  std::vector<Layer3DPaintCommand> result;
  for (std::size_t index = 0; index < program.size(); ++index) {
    prefixes[index] = result.size();
    auto command = program[index];
    std::optional<std::size_t> reference = command.index;
    switch (command.operation) {
      case Operation::enter_scope:
      case Operation::leave_scope: reference = mapped(remap.paint_scopes, command.index); break;
      case Operation::draw_item: reference = mapped(remap.items, command.index); break;
      case Operation::draw_layer: reference = mapped(layers, command.index); break;
      case Operation::draw_particles:
        if (!command.particles || std::ranges::find(remap.retained_artboards, command.particles->artboard) == remap.retained_artboards.end()) reference.reset();
        else if (remap.output_from_source) {
          auto frame = std::make_shared<Particle3DFrame>(*command.particles);
          frame->board_to_world = compose(*remap.output_from_source, frame->board_to_world);
          command.particles = std::move(frame);
        }
        break;
      case Operation::replace_region: break;
    }
    if (!reference) continue;
    command.index = *reference;
    events[index] = result.size();
    result.push_back(command);
  }
  prefixes.back() = result.size();
  for (auto& command : result)
    if (command.operation == Operation::enter_scope || command.operation == Operation::leave_scope)
      command.matching = required(events, command.matching);
  program = std::move(result);
  return prefixes;
}

void offset_program(std::vector<Layer3DPaintCommand>& program, std::size_t item_offset,
                    std::size_t scope_offset, std::size_t layer_offset, std::size_t event_offset = 0) {
  for (auto& command : program) {
    switch (command.operation) {
      case Operation::enter_scope:
      case Operation::leave_scope:
        command.index += scope_offset;
        command.matching += event_offset;
        break;
      case Operation::draw_item: command.index += item_offset; break;
      case Operation::draw_layer: command.index += layer_offset; break;
      case Operation::draw_particles:
      case Operation::replace_region: break;
    }
  }
}
}  // namespace

const Layer3DScope* find_layer_3d(const Layer3DScene& scene, const Layer3DKey& key) noexcept {
  const auto found = std::ranges::find(scene.layers, key, &Layer3DScope::key);
  return found == scene.layers.end() ? nullptr : &*found;
}

const Layer3DSupportReport& layer_3d_support(const Layer3DScene& scene) noexcept { return scene.support; }

bool validate_layer_3d_scene(const EvaluatedScene& scene, std::string* error) {
  if (error) error->clear();
  if (!scene.layers_3d) return true;
  const auto& publication = *scene.layers_3d;
  const auto fail = [&](const char* message) {
    if (error) *error = message;
    return false;
  };
  const auto valid_scope = [&](std::size_t index) {
    if (index >= scene.paint_scopes.size()) return false;
    const auto& scope = scene.paint_scopes[index];
    return !scope.owner.empty() && scope.begin <= scope.end && scope.end <= scene.items.view().size();
  };
  std::vector<std::size_t> layer_draws(publication.layers.size());
  std::unordered_map<Layer3DKey, std::size_t, Layer3DKeyHash> keys;
  for (std::size_t i = 0; i < publication.layers.size(); ++i)
    if (!keys.emplace(publication.layers[i].key, i).second) return fail("Duplicate 3D Layer occurrence");
  std::vector<std::size_t> parents(publication.layers.size(), kLayer3DNoIndex);
  for (std::size_t i = 0; i < publication.layers.size(); ++i) if (const auto& parent = publication.layers[i].parent_layer) {
    const auto found = keys.find(*parent);
    if (found == keys.end() || found->second == i) return fail("Invalid parent 3D Layer");
    parents[i] = found->second;
  }
  std::vector<unsigned char> visited(publication.layers.size());
  for (std::size_t i = 0; i < parents.size(); ++i) {
    std::vector<std::size_t> path;
    auto node = i;
    while (node != kLayer3DNoIndex && !visited[node]) {
      visited[node] = 1; path.push_back(node); node = parents[node];
    }
    if (node != kLayer3DNoIndex && visited[node] == 1) return fail("Cyclic parent 3D Layer");
    for (const auto seen : path) visited[seen] = 2;
  }
  std::unordered_set<Layer3DParticipantId, Layer3DParticipantIdHash> ownership;
  std::unordered_set<std::size_t> owned_items;
  const auto validate_program = [&](const std::vector<Layer3DPaintCommand>& program,
                                    const Layer3DScope* layer) {
    std::vector<std::size_t> stack;
    std::vector<std::size_t> accumulators;
    std::vector<std::size_t> region_draws(layer ? layer->regions.size() : 0);
    for (std::size_t index = 0; index < program.size(); ++index) {
      accumulators.push_back(stack.empty() ? kLayer3DNoIndex : program[stack.back()].index);
      const auto& command = program[index];
      const bool scope_event = command.operation == Operation::enter_scope || command.operation == Operation::leave_scope;
      if (!scope_event && command.matching != kLayer3DNoIndex) return false;
      switch (command.operation) {
        case Operation::enter_scope:
          if (!valid_scope(command.index) || command.matching <= index ||
              command.matching >= program.size() || (layer && command.index == layer->boundary_scope)) return false;
          if (program[command.matching].operation != Operation::leave_scope ||
              program[command.matching].index != command.index || program[command.matching].matching != index) return false;
          stack.push_back(index);
          break;
        case Operation::leave_scope:
          if (stack.empty() || stack.back() != command.matching ||
              program[stack.back()].index != command.index || program[stack.back()].matching != index) return false;
          stack.pop_back();
          break;
        case Operation::draw_particles:
          if (!command.particles) return false;
          break;
        case Operation::draw_item:
          if (command.index >= scene.items.view().size()) return false;
          if (layer && scene.items.view()[command.index].artboard_owner != layer->key.artboard) return false;
          break;
        case Operation::replace_region: {
          if (!layer || command.index >= layer->regions.size() || ++region_draws[command.index] != 1) return false;
          const auto& prefix = layer->regions[command.index].receiver_prefix;
          if (prefix.command_end != index || prefix.command_end >= accumulators.size() ||
              accumulators[prefix.command_end] != prefix.accumulator_scope ||
              accumulators.back() != prefix.accumulator_scope) return false;
          break;
        }
        case Operation::draw_layer: {
          if (command.index >= publication.layers.size() || ++layer_draws[command.index] != 1) return false;
          const auto& drawn = publication.layers[command.index];
          if (stack.empty() || program[stack.back()].index != drawn.boundary_scope) return false;
          if (layer ? drawn.parent_layer != std::optional{layer->key} : drawn.parent_layer.has_value()) return false;
          break;
        }
        default: return false;
      }
    }
    return stack.empty() && std::ranges::all_of(region_draws, [](auto count) { return count == 1; });
  };
  for (std::size_t index = 0; index < publication.layers.size(); ++index) {
    const auto& layer = publication.layers[index];
    if (layer.key.owner.empty() || layer.key.occurrence.owner.empty() || !layer.key.occurrence.solid_owner.empty() ||
        layer.settings.owner != layer.key.owner || !valid_layer_3d(layer.settings) ||
        std::ranges::find(scene.artboards, layer.key.artboard, &EvaluatedArtboard::id) == scene.artboards.end())
      return fail("Invalid 3D Layer key or sampled settings");
    if (!valid_scope(layer.boundary_scope) ||
        scene.paint_scopes[layer.boundary_scope].owner != layer.key.owner)
      return fail("Missing mandatory 3D Layer boundary");
    if (!finite_bounds(layer.source_bounds) ||
        (layer.projected_output_bounds && !finite_bounds(*layer.projected_output_bounds)))
      return fail("Invalid 3D Layer bounds");
    for (std::size_t participant_index = 0; participant_index < layer.participants.size(); ++participant_index) {
      const auto& participant = layer.participants[participant_index];
      const auto& id = participant.id;
      if (id.intent_owner.empty() || id.occurrence.owner.empty() ||
          (id.kind == Layer3DParticipantKind::solid ? id.intent_owner != id.occurrence.solid_owner
                                                  : !id.occurrence.solid_owner.empty()) ||
          !unique_indices(participant.items)) return fail("Invalid 3D participant identity");
      switch (id.kind) {
        case Layer3DParticipantKind::gltf_mesh:
        case Layer3DParticipantKind::particle_objects:
        case Layer3DParticipantKind::solid:
        case Layer3DParticipantKind::artwork:
        case Layer3DParticipantKind::catcher:
        case Layer3DParticipantKind::area_light: break;
        default: return fail("Invalid 3D participant kind");
      }
      if (!ownership.insert(id).second) return fail("3D participant has multiple layer owners");
      for (const auto value : participant.artboard_from_local.m)
        if (!std::isfinite(value)) return fail("Invalid 3D participant placement");
      for (const auto item : participant.items)
        if (item >= scene.items.view().size() || scene.items.view()[item].artboard_owner != layer.key.artboard ||
            !owned_items.insert(item).second) return fail("Invalid or multiply owned 3D participant item");
      if (participant.primary_region) {
        if (*participant.primary_region >= layer.regions.size()) return fail("Invalid primary region");
        const auto& primary = layer.regions[*participant.primary_region].primary_participants;
        if (std::ranges::find(primary, participant_index) == primary.end()) return fail("Missing primary participant");
      }
    }
    for (std::size_t region_index = 0; region_index < layer.regions.size(); ++region_index) {
      const auto& region = layer.regions[region_index];
      if (region.id.layer != layer.key || region.id.ordinal != region_index ||
          region.id.program_revision != layer.revisions.composition || !finite_bounds(region.source_bounds) ||
          !unique_indices(region.primary_participants) || !unique_indices(region.original_items) ||
          (region.kind != Layer3DRegionKind::planar && region.kind != Layer3DRegionKind::spatial))
        return fail("Invalid 3D region identity or bounds");
      for (const auto participant : region.primary_participants)
        if (participant >= layer.participants.size() || layer.participants[participant].primary_region != region_index)
          return fail("Invalid region primary participant");
      for (const auto item : region.original_items)
        if (item >= scene.items.view().size() || scene.items.view()[item].artboard_owner != layer.key.artboard)
          return fail("Invalid region item order");
    }
    if (!validate_program(layer.body_program, &layer)) return fail("Invalid 3D Layer body program or receiver prefix");
  }
  if (!validate_program(publication.outer_program, nullptr) ||
      !std::ranges::all_of(layer_draws, [](auto count) { return count == 1; }))
    return fail("Invalid outer 3D Layer paint program");
  return true;
}

std::shared_ptr<const Layer3DScene> remap_layer_3d_scene(const Layer3DScene& source, const Layer3DSceneRemap& remap) {
  check_map(remap.items);
  check_map(remap.paint_scopes);
  auto result = std::make_shared<Layer3DScene>();
  result->support = source.support;
  IndexMap layers(source.layers.size());
  for (std::size_t index = 0; index < source.layers.size(); ++index) {
    const auto& layer = source.layers[index];
    if (std::ranges::find(remap.retained_artboards, layer.key.artboard) == remap.retained_artboards.end()) continue;
    layers[index] = result->layers.size();
    result->layers.push_back(layer);
  }
  const auto bounds = [&](Rect value) {
    return remap.output_from_source ? transformed_bounds(value, *remap.output_from_source) : value;
  };
  for (auto& layer : result->layers) {
    if (layer.parent_layer && !find_layer_3d(*result, *layer.parent_layer))
      throw std::invalid_argument("Removed the parent of a retained 3D Layer");
    layer.boundary_scope = required(remap.paint_scopes, layer.boundary_scope);
    layer.source_bounds = bounds(layer.source_bounds);
    if (layer.projected_output_bounds) layer.projected_output_bounds = bounds(*layer.projected_output_bounds);
    IndexMap participants(layer.participants.size());
    std::vector<Layer3DParticipant> retained;
    for (std::size_t index = 0; index < layer.participants.size(); ++index) {
      auto participant = layer.participants[index];
      const bool painted = !participant.items.empty();
      remap_indices(participant.items, remap.items);
      if (painted && participant.items.empty()) continue;
      participants[index] = retained.size();
      retained.push_back(std::move(participant));
    }
    layer.participants = std::move(retained);
    const auto prefixes = remap_program(layer.body_program, remap, layers);
    for (auto& region : layer.regions) {
      remap_indices(region.primary_participants, participants);
      remap_indices(region.original_items, remap.items);
      region.source_bounds = bounds(region.source_bounds);
      auto& prefix = region.receiver_prefix;
      if (prefix.accumulator_scope != kLayer3DNoIndex)
        prefix.accumulator_scope = required(remap.paint_scopes, prefix.accumulator_scope);
      if (prefix.command_end >= prefixes.size()) throw std::invalid_argument("Invalid 3D Layer receiver prefix");
      prefix.command_end = prefixes[prefix.command_end];
    }
  }
  result->outer_program = source.outer_program;
  (void)remap_program(result->outer_program, remap, layers);
  return result;
}

void append_layer_3d_scene(Layer3DScene& destination, const Layer3DScene& source,
                           std::size_t item_offset, std::size_t paint_scope_offset) {
  Layer3DScene result = destination;
  if (result.layers.empty() && result.outer_program.empty() && result.support == Layer3DSupportReport{})
    result.support = source.support;
  else if (result.support != source.support)
    throw std::invalid_argument("3D Layer publications have different whole-document support reports");
  const auto layer_offset = result.layers.size();
  for (auto layer : source.layers) {
    if (find_layer_3d(result, layer.key)) throw std::invalid_argument("Duplicate appended 3D Layer occurrence");
    layer.boundary_scope += paint_scope_offset;
    for (auto& participant : layer.participants)
      for (auto& item : participant.items) item += item_offset;
    for (auto& region : layer.regions) {
      for (auto& item : region.original_items) item += item_offset;
      if (region.receiver_prefix.accumulator_scope != kLayer3DNoIndex)
        region.receiver_prefix.accumulator_scope += paint_scope_offset;
    }
    offset_program(layer.body_program, item_offset, paint_scope_offset, layer_offset);
    result.layers.push_back(std::move(layer));
  }
  auto program = source.outer_program;
  offset_program(program, item_offset, paint_scope_offset, layer_offset, result.outer_program.size());
  result.outer_program.insert(result.outer_program.end(), program.begin(), program.end());
  destination = std::move(result);
}
}  // namespace vecto::core
