#include "node_graph_automata.hpp"

#include "node_graph_cloner_effectors.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/graph_effector.hpp"
#include "vecto/core/node_graph_native.hpp"

#include <array>
#include <cmath>

namespace vecto::core::graph_engine {
namespace {
std::string automata_key(const Context& ctx) {
  const auto& graph = ctx.graph();
  std::string key = graph.owner.text() + '/' + graph.tag.text();
  for (const auto& group : graph.path) key += '/' + group.text();
  return key + '/' + ctx.node->id.text();
}

// Effector Lists build fresh Field ids on every evaluation; a population's responses follow
// their Automata Data sources by traversal position, which only a structural edit changes.
void rebind_responses(AutomataPopulation& population, const Document& list, const GenerateModifierIntent& intent) {
  const auto sources = automata_response_sources(list, list, intent);
  if (sources.size() != population.responses.size()) return;
  for (std::size_t i = 0; i < sources.size(); ++i) population.responses[i].field = sources[i];
}

// Advances the artboard's replay to the clock tick of `seconds`, rebuilding it under the
// hierarchy's reset rules: any authored edit, a context change or a backward seek replays from
// the seed at tick zero. Returns the replayed state, or null with `error` set.
GraphAutomataState* replay(GraphPass& pass, const Context& ctx, GraphAutomataState& state, double seconds,
    std::string& error) {
  const auto& graph = ctx.graph();
  const auto* board = pass.document.owning_artboard(graph.owner);
  // The history pass inspects this node so it ticks even when no output consumes it.
  const auto* origin = ctx.origin();
  const std::array<GraphNodeRef, 1> inspected{origin ? *origin : GraphNodeRef{{graph.owner, graph.tag}, ctx.node->id}};
  const double fps = board ? board->timeline.fps : pass.document.timeline().fps;
  const auto target = automata_clock_target(seconds);
  auto& replay = state.replays[board ? board->id.text() : std::string{}];
  const auto& authored = pass.authored ? *pass.authored : pass.document;
  if (!replay.history || replay.document != authored.id() || replay.revision != authored.mutation_revision() ||
      !replay.clock || target < *replay.clock || !(replay.context == pass.geometry_context)) {
    replay.history = std::make_unique<GraphEvaluationCache>();
    replay.history->document = authored.id();  // keeps the first pass from resetting the replay marker
    replay.history->automata = std::make_shared<GraphAutomataState>();
    replay.history->automata->replaying = true;
    replay.clock.reset();
    replay.document = authored.id();
    replay.revision = authored.mutation_revision();
    replay.context = pass.geometry_context;
  }
  for (std::uint64_t tick = replay.clock ? *replay.clock + 1 : 0; tick <= target; ++tick) {
    if (pass.cancellation.stop_requested()) { error = "Automata history evaluation was cancelled."; return nullptr; }
    const double time = static_cast<double>(tick) / kAutomataClock;
    replay.history->automata->time = time;
    Document sampled = authored;
    apply_animation_samples(sampled, sample_animation_frame(authored, time * fps, true), authored.mutation_revision() + 1, {});
    (void)evaluate_node_graphs(sampled, time * fps, &authored, replay.history.get(), inspected, pass.geometry_context, {},
        pass.images, pass.audio, -1, pass.cancellation, pass.outer, pass.data_tables);
    replay.clock = tick;
  }
  return replay.history->automata.get();
}
}  // namespace

std::optional<GraphValue> evaluate_graph_automata(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds) {
  const auto& node = *ctx.node;
  const auto* list = inputs.size() > 1 ? std::get_if<GraphEffectorPtr>(&inputs[1]) : nullptr;
  // Without an Effector List no Automata Data Field can show the cells: plain clones.
  if (!list || !*list) return evaluate_graph_native(node, inputs, error, time_seconds, {});
  if (!std::isfinite(time_seconds) || time_seconds > 86400.0) {
    error = "Automata time exceeds the 24-hour simulation domain"; return {};
  }
  if (!pass.cache.automata) pass.cache.automata = std::make_shared<GraphAutomataState>();
  auto& state = *pass.cache.automata;
  const auto key = automata_key(ctx);
  const GraphAutomataSnapshot snapshot = [&](const GenerateModifierIntent& intent,
      const ClonerPlacementResult& placements, const Document& document, std::string& message)
      -> std::shared_ptr<const AutomataSnapshot> {
    if (state.replaying) {
      // One fixed-clock tick of the nested history; graph Automata use their base settings
      // because Field masks belong to document objects.
      auto& population = state.populations[key];
      rebind_responses(population, document, intent);
      std::optional<std::string> warning;
      if (!advance_automata_population(population, document, document, intent, placements, {}, state.time,
          !population.initialized, warning)) {
        state.populations.erase(key);
        state.warnings[key] = warning.value_or("Automata population cannot be evaluated.");
        message = state.warnings[key]; return nullptr;
      }
      state.warnings.erase(key);
      trim_automata_populations(state.populations, key);
      const auto& advanced = state.populations.at(key);
      return automata_population_snapshot(advanced, document, intent.id, placements, state.time);
    }
    auto* replayed = replay(pass, ctx, state, time_seconds, message);
    if (!replayed) return nullptr;
    const auto found = replayed->populations.find(key);
    if (found == replayed->populations.end()) {
      const auto warning = replayed->warnings.find(key);
      message = warning != replayed->warnings.end() ? warning->second : "Automata population is unavailable.";
      return nullptr;
    }
    rebind_responses(found->second, document, intent);
    return automata_population_snapshot(found->second, document, intent.id, placements, time_seconds);
  };
  return evaluate_graph_cloner_effectors(pass, ctx, inputs, error, time_seconds, snapshot);
}
}  // namespace vecto::core::graph_engine
