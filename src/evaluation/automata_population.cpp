#include "automata_population.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {
bool structural_change(const AutomataSettings& a, const AutomataSettings& b) {
  return a.seed != b.seed || a.density != b.density || a.start != b.start || a.rule != b.rule ||
      a.states != b.states || a.neighborhood != b.neighborhood || a.boundary != b.boundary ||
      a.radius != b.radius || a.neighbors != b.neighbors;
}
bool response_source(const Document& document, const FieldIntent& field) {
  if (field.kind == FieldKind::automata_data) return true;
  const auto* base = document.find_field(field.id);
  if (base && base->kind == FieldKind::automata_data) return true;
  const auto* track = document.find_raw_only_animation_track(field.id, kFieldKind);
  return track && track->enabled && std::ranges::any_of(track->keys, [](const auto& key) {
    const auto* kind = std::get_if<std::string>(&key.value);
    return kind && *kind == "automata_data";
  });
}
std::vector<double> signals(const AutomataPopulation& state) {
  std::vector<double> values; values.reserve(state.cells.size());
  for (const auto cell : state.cells) values.push_back(automata_signal(cell, state.settings));
  return values;
}
}  // namespace

std::size_t AutomataPopulation::bytes() const {
  std::size_t result = cells.size() + placements.transforms.size() * sizeof(AffineTransform) +
      placements.random_indices.size() * sizeof(std::uint32_t) +
      placements.depths.size() * sizeof(SpatialTransformIntent);
  for (const auto& row : graph.neighbors) result += sizeof(row) + row.capacity() * sizeof(std::uint32_t);
  for (const auto& response : responses) result += response.transitions.capacity() * sizeof(AutomataTransition);
  return result;
}

std::uint64_t automata_clock_target(double seconds) {
  return static_cast<std::uint64_t>(std::floor(std::max(0.0, seconds) * kAutomataClock + 1e-8));
}

std::vector<Uuid> automata_response_sources(const Document& sampled, const Document& authored,
    const GenerateModifierIntent& intent) {
  std::vector<Uuid> result;
  for (const auto& assignment : intent.cloner_effectors) if (const auto* effector = sampled.find_effector(assignment.effector_id))
    for (const auto& layer : effector->fields) if (const auto* field = sampled.find_field(layer.field_id))
      visit_field_sources(sampled, *field, [&](const FieldIntent& source) {
        if (response_source(authored, source) && std::ranges::find(result, source.id) == result.end())
          result.push_back(source.id);
      });
  return result;
}

bool advance_automata_population(AutomataPopulation& state, const Document& sampled, const Document& authored,
    const GenerateModifierIntent& intent, const ClonerPlacementResult& placements, const AutomataMask& mask,
    double time, bool initial, std::optional<std::string>& warning) {
  const auto masked = [&](double base, std::string_view property, double minimum) {
    return mask ? mask(base, property, minimum) : std::vector<double>{};
  };
  const bool reset = !state.initialized || structural_change(state.settings, intent.automata) ||
      state.placements.random_indices != placements.random_indices ||
      !std::ranges::equal(state.placements.transforms, placements.transforms, [](const auto& a, const auto& b) {
        return a.tx == b.tx && a.ty == b.ty;
      }) ||
      !std::ranges::equal(state.placements.depths, placements.depths, [](const auto& a, const auto& b) {
        return a.position_z == b.position_z;
      });
  state.settings = intent.automata;
  if (reset) {
    state.graph = automata_graph(intent, intent.automata, placements);
    if (state.graph.warning) { warning = state.graph.warning; return false; }
    auto seed = intent.automata; const auto density = masked(seed.density, "automata.density", 0.0);
    if (!density.empty()) seed.density = 1.0;
    state.cells = automata_seed(seed, placements.random_indices, density);
    state.phase = 0; state.generation = 0; state.initialized = true;
    state.placements = placements;
    state.placements.attributes.clear(); state.placements.attributes.shrink_to_fit();
    state.responses.clear();
    for (const auto& id : automata_response_sources(sampled, authored, intent)) state.responses.push_back({id, {}});
  }
  bool changed = reset;
  if (!initial && !reset && time > intent.automata.start) {
    state.phase += intent.automata.speed / kAutomataClock;
    if (state.phase >= 1.0 - 1e-10) {
      state.phase = std::max(0.0, state.phase - 1.0);
      auto rules = intent.automata; const auto activity = masked(rules.probability, "automata.probability", 0.0);
      if (!activity.empty()) rules.probability = 1.0;
      const auto biases = masked(rules.bias, "automata.bias", -1.0);
      automata_step(state.graph, rules, state.placements.random_indices, ++state.generation, state.cells, activity, biases);
      changed = true;
    }
  }
  if (changed) {
    const auto values = signals(state);
    for (auto& response : state.responses) if (const auto* field = sampled.find_field(response.field))
      automata_response_change(response, *field, values, state.placements.random_indices, time, state.generation, reset);
  }
  return true;
}

std::shared_ptr<AutomataSnapshot> automata_population_snapshot(const AutomataPopulation& state,
    const Document& document, const Uuid& owner, const ClonerPlacementResult& current, double seconds) {
  auto snapshot = std::make_shared<AutomataSnapshot>(); snapshot->owner = owner; snapshot->raw = signals(state);
  for (const auto& response : state.responses) if (const auto* field = document.find_field(response.field);
      field && field->kind == FieldKind::automata_data) {
    auto& values = snapshot->fields[field->id.text()]; values.reserve(response.transitions.size());
    for (const auto& transition : response.transitions) values.push_back(automata_response_value(transition, *field, seconds));
  }
  // Layout edits between fixed-clock samples cannot transfer a cell's value to
  // another identity. Newly appearing sites become active at the next clock tick.
  if (current.random_indices != state.placements.random_indices) {
    std::unordered_map<std::uint32_t, std::size_t> members;
    for (std::size_t i = 0; i < state.placements.random_indices.size(); ++i) members.emplace(state.placements.random_indices[i], i);
    const auto reorder = [&](std::vector<double>& values) {
      std::vector<double> next(current.random_indices.size());
      for (std::size_t i = 0; i < next.size(); ++i) if (const auto found = members.find(current.random_indices[i]); found != members.end())
        next[i] = values[found->second];
      values = std::move(next);
    };
    reorder(snapshot->raw);
    for (auto& [id, values] : snapshot->fields) reorder(values);
  }
  return snapshot;
}

void trim_automata_populations(std::map<std::string, AutomataPopulation>& populations, const std::string& keep) {
  std::size_t bytes{};
  for (const auto& entry : populations) bytes += entry.second.bytes();
  while (populations.size() > kAutomataPopulationLimit || bytes > kAutomataPopulationBytes) {
    auto entry = populations.begin();
    if (entry->first == keep && populations.size() > 1) ++entry;
    bytes -= entry->second.bytes(); populations.erase(entry);
  }
}
}  // namespace vecto::core
