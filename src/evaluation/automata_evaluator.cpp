#include "automata_evaluator.hpp"
#include "automata_population.hpp"
#include "effector_field_evaluator.hpp"
#include "point_field_source.hpp"
#include "curve_reference.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace vecto::core {
struct AutomataEvaluationState final {
  // At most eight populations / 64 MiB of reconstructible checkpoints. Each
  // population retains its most recent complete fixed-clock sample, never a
  // fractional display state. Backwards seeks replay from the authored seed.
  std::map<std::string, AutomataPopulation> populations;
};
std::shared_ptr<AutomataEvaluationState> make_automata_evaluation_state() {
  return std::make_shared<AutomataEvaluationState>();
}
std::shared_ptr<const AutomataSnapshot> evaluate_automata(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const ClonerPlacementResult& current, double seconds,
    AutomataEvaluationState& cache, std::optional<std::string>& warning) {
  const auto& authored = eval.authored ? *eval.authored : document;
  if (!std::isfinite(seconds) || seconds > 86400.0) {
    warning = "Automata time exceeds the 24-hour simulation domain"; return {};
  }
  const auto target = automata_clock_target(seconds);
  auto& state = cache.populations[generator.id.text()];
  if (state.document != authored.id() || state.revision != authored.render_revision() || target < state.clock) state = {};
  state.document = authored.id(); state.revision = authored.render_revision();
  Document sampled = authored;
  const auto* board = authored.owning_artboard(generator.id);
  const double fps = board ? authored.timeline(board->id).fps : authored.timeline().fps;
  const bool animated = std::ranges::any_of(authored.composed_read_animation_tracks(), [](const auto& track) {
    return track.enabled && !track.keys.empty();
  });
  const bool driven = authored.has_node_graphs();
  GraphEvaluationCache graphs;
  const auto sample = [&](double time, const EvalContext& history) {
    if (animated || driven || !generator.field_assignments.empty() || point_generation_reference(generator)) {
      sampled = authored;
      apply_animation_samples(sampled, sample_animation_frame(authored, time * fps, true),
          authored.mutation_revision() + 1, {});
      if (driven) {
        const auto result = evaluate_node_graphs(sampled, history.frame, &authored, &graphs, {},
            {EvaluationQuality::final, {}, {}}, {}, history.images, history.audio, -1, {}, &history);
        apply_graph_writes(sampled, result.writes, authored.mutation_revision() + 1, {});
      }
    }
  };
  const auto advance = [&](double time, bool initial) {
    EvalContext history = eval; history.sampled = &sampled; history.frame = time * fps;
    // The simulation runs in the generator's authored frame, so its Fields stay authored too.
    history.instance_placements = nullptr;
    const GraphCaptureChain capturing{eval.geometry_captures, authored.id(), generator.id};
    history.geometry_captures = &capturing;
    history.curves = {}; history.regions = {}; history.curve_document = nullptr;
    sample(time, history);
    const auto* intent = sampled.find_generate_modifier(generator.id);
    if (!intent) return false;
    const auto inverse_matrix = inverse(sampled.world_matrix(generator.id).value_or(AffineTransform{}));
    if (!inverse_matrix) { warning = "Automata transform cannot be inverted"; return false; }
    RectangleEvaluator references;
    const auto capture = [&](const Uuid& id, std::shared_ptr<const EvaluatedPointSource>* cloud) {
      std::vector<DrawItem> items;
      if (GraphCaptureChain::recursive(history.geometry_captures, authored.id(), id)) return items;
      const GraphCaptureChain reference{history.geometry_captures, authored.id(), id};
      auto context = history; context.geometry_captures = &reference;
      GeometryEvaluationContext quality; quality.quality = EvaluationQuality::final;
      if (!references.capture_graph_branch(context, sampled, id, history.frame, items, quality, cloud).ok)
        items.clear();
      return items;
    };
    const PointSourceResolver points = [&](const Uuid& id) {
      std::shared_ptr<const EvaluatedPointSource> cloud; (void)capture(id, &cloud); return cloud;
    };
    const GeometryReferenceResolver geometry = [&](const Uuid& id) { return capture(id, nullptr); };
    history.points = [&](const Uuid& id, bool handles) -> std::shared_ptr<const PointFieldIndex> {
      if (const auto controls = point_field_controls(sampled, id, handles)) return controls;
      const auto cloud = points(id); return cloud ? point_field_cloud(sampled, id, *cloud) : nullptr;
    };
    // Connectivity is always built before Effectors. The shared placement code
    // supplies stable identities, including clipped-grid and point-cloud IDs.
    const bool static_layout = !animated && !driven && intent->cloner_distribution != ClonerDistribution::path &&
        !point_generation_reference(*intent);
    std::optional<ClonerPlacementResult> evaluated;
    const auto& placements = static_layout ? current : evaluated.emplace(evaluate_point_placements(
        sampled, *intent, *inverse_matrix, {}, points, geometry, EvaluationQuality::final, time));
    if (placements.warning) { warning = placements.warning; return false; }
    auto masks = intent->field_assignments.empty() ? FieldStackSampler{} :
        prepare_field_stack_sampler(history, sampled, *inverse_matrix, intent->field_assignments);
    const AutomataMask mask = [&](double base, std::string_view property, double minimum) {
      std::vector<double> result;
      if (!masks) return result;
      result.reserve(placements.transforms.size());
      for (std::uint32_t i = 0; i < placements.transforms.size(); ++i) {
        const auto& transform = placements.transforms[i];
        SelectionSample member; member.owner = &generator.id; member.occurrence = i;
        const auto value = masks.evaluate(base, {transform.tx, transform.ty}, placements.random_indices[i], member,
            {i, static_cast<std::uint32_t>(placements.transforms.size())}, property).weighted();
        result.push_back(std::clamp(value, minimum, 1.0));
      }
      return result;
    };
    return advance_automata_population(state, sampled, authored, *intent, placements, mask, time, initial, warning);
  };
  if (!state.initialized && !advance(0.0, true)) { cache.populations.erase(generator.id.text()); return {}; }
  for (; state.clock < target; ) {
    if (!advance(static_cast<double>(state.clock + 1) / kAutomataClock, false)) {
      cache.populations.erase(generator.id.text()); return {};
    }
    ++state.clock;
  }
  auto snapshot = automata_population_snapshot(state, document, generator.id, current, seconds);
  trim_automata_populations(cache.populations, generator.id.text());
  return snapshot;
}
}  // namespace vecto::core
