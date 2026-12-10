#include "fx_bake_binding.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/fx_bake.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
namespace {
bool has_baker(std::span<const EvaluatedStyleProgram> styles) {
  return std::ranges::any_of(styles, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) { return fx.type == EffectType::fx_baker; });
  });
}
bool scene_has_baker(const EvaluatedScene& scene, unsigned depth) {
  return depth < 32 && std::ranges::any_of(scene.items.view(), [&](const DrawItem& item) {
    return has_baker(item.style_program.view()) || (item.filter_input && scene_has_baker(*item.filter_input, depth + 1));
  });
}
std::optional<ContentFingerprint> fingerprint(const Document& document, const Uuid& owner, const Uuid& baker,
                                              std::int64_t frame) {
  if (FxBakeFingerprintScope::scoped()) {
    const auto* table = FxBakeFingerprintScope::active();
    if (!table) return std::nullopt;
    const auto found = table->frames.find({FxBakeFingerprintTable::key(owner, baker), frame});
    return found == table->frames.end() ? std::nullopt : std::optional{found->second};
  }
  return fx_bake_fingerprint(document, owner, baker, frame);
}
// What each evaluated entry should hold: whether it is bypassed for a bake, and a Baker's
// stored frame.
struct Bound final {
  bool bypass{};
  std::optional<FxBakeHandle> baked;
};
using Plan = std::vector<std::vector<Bound>>;  // per style, per entry

std::optional<FxBakeHandle> stored(const Document& document, const Uuid& owner, const Uuid& baker, std::int64_t frame) {
  const auto print = fingerprint(document, owner, baker, frame);
  if (!print) return std::nullopt;
  return FxBakeStore::instance().find({document.id(), owner, baker}, frame, *print);
}

// Graph Bakers (docs/features/fx-graph.md, section 17) of one FX Graph: a baked Baker shows
// its frame, and the members whose results reach Output only through baked Bakers are
// bypassed. Bakers inside Repeat zones have no step and stay live.
void plan_graph(const Document& document, std::int64_t frame, const Uuid& owner, const EvaluatedEffect& container,
                const std::vector<EvaluatedEffect>& effects, std::vector<Bound>& bound) {
  const auto& graph = *container.fx_graph;
  bool any{};
  std::vector<bool> baked(graph.steps.size());
  for (std::size_t at = 0; at < graph.steps.size(); ++at) {
    const auto& step = graph.steps[at];
    if (step.merge || step.collect || step.choose || step.effect >= effects.size()) continue;
    const auto& fx = effects[step.effect];
    if (fx.type != EffectType::fx_baker || !fx.enabled || fx.effect != step.member) continue;
    if (auto handle = stored(document, owner, fx.effect, frame)) {
      bound[step.effect].baked = std::move(handle);
      baked[at] = any = true;
    }
  }
  if (!any) return;
  const auto slots = static_cast<std::size_t>(kFxSlotFirstStep) + graph.steps.size();
  std::vector<bool> needed(slots);
  const auto need = [&](std::int32_t slot) {
    if (slot >= 0 && static_cast<std::size_t>(slot) < slots) needed[static_cast<std::size_t>(slot)] = true;
  };
  need(graph.output);
  if (graph.output_masked) need(graph.output_mask);
  std::unordered_set<std::uint32_t> live;
  for (auto at = graph.steps.size(); at-- > 0;) {
    const auto& step = graph.steps[at];
    if (!needed[static_cast<std::size_t>(step.output)]) continue;
    live.insert(step.effect);
    if (!baked[at]) for (const auto slot : step.inputs) need(slot);
  }
  for (const auto& step : graph.steps)
    if (!live.contains(step.effect) && step.effect < bound.size() && effects[step.effect].type != EffectType::mask)
      bound[step.effect].bypass = true;
}

// The lowest root-level Baker with a valid frame wins: it replaces the most work. Entries
// below it keep their graph Bakers.
Plan plan(const Document& document, std::optional<std::int64_t> whole, const Uuid& owner,
          std::span<const EvaluatedStyleProgram> styles) {
  Plan result(styles.size());
  for (std::size_t s = 0; s < styles.size(); ++s) result[s].resize(styles[s].effects.size());
  if (!whole) return result;
  const auto frame = *whole;
  std::optional<std::pair<std::size_t, std::size_t>> root;
  for (std::size_t s = styles.size(); s-- > 0 && !root;)
    for (std::size_t e = styles[s].effects.size(); e-- > 0;) {
      const auto& fx = styles[s].effects[e];
      if (fx.type != EffectType::fx_baker || fx.group || !fx.enabled) continue;
      if (auto handle = stored(document, owner, fx.effect, frame)) {
        result[s][e].baked = std::move(handle);
        root = {s, e};
        break;
      }
    }
  for (std::size_t s = 0; s < styles.size(); ++s)
    for (std::size_t e = 0; e < styles[s].effects.size(); ++e) {
      const auto& fx = styles[s].effects[e];
      // Masks stay: they only shape the stages they target, all of which are bypassed.
      if (root && (s < root->first || (s == root->first && e < root->second))) {
        result[s][e].bypass = fx.type != EffectType::mask;
        continue;
      }
      if (fx.type == EffectType::fx_graph && fx.enabled && fx.fx_graph)
        plan_graph(document, frame, owner, fx, styles[s].effects, result[s]);
    }
  return result;
}
bool matches(std::span<const EvaluatedStyleProgram> styles, const Plan& plan) {
  for (std::size_t s = 0; s < styles.size(); ++s)
    for (std::size_t e = 0; e < styles[s].effects.size(); ++e) {
      const auto& fx = styles[s].effects[e];
      const auto& bound = plan[s][e];
      if (fx.baked_bypass != bound.bypass) return false;
      if (fx.type == EffectType::fx_baker && fx.baked != bound.baked) return false;
    }
  return true;
}
void apply(std::vector<EvaluatedStyleProgram>& styles, const Plan& plan) {
  for (std::size_t s = 0; s < styles.size(); ++s)
    for (std::size_t e = 0; e < styles[s].effects.size(); ++e) {
      auto& fx = styles[s].effects[e];
      fx.baked_bypass = plan[s][e].bypass;
      if (fx.type == EffectType::fx_baker) fx.baked = plan[s][e].baked;
    }
}
// Shared scene storage is copied only when a Baker's state actually changes.
bool current(const Document& document, std::optional<std::int64_t> frame, const EvaluatedScene& scene, unsigned depth) {
  return depth >= 32 || std::ranges::all_of(scene.items.view(), [&](const DrawItem& item) {
    return (!item.filter_input || current(document, frame, *item.filter_input, depth + 1)) &&
        (!has_baker(item.style_program.view()) ||
         matches(item.style_program.view(), plan(document, frame, item.owner, item.style_program.view())));
  });
}
void bind_scene(const Document& document, std::optional<std::int64_t> frame, EvaluatedScene& scene, unsigned depth) {
  if (!scene_has_baker(scene, depth) || current(document, frame, scene, depth)) return;
  for (auto& item : scene.items.edit()) {
    if (item.filter_input && !current(document, frame, *item.filter_input, depth + 1)) {
      auto input = std::make_shared<EvaluatedScene>(*item.filter_input);
      bind_scene(document, frame, *input, depth + 1);
      item.filter_input = std::move(input);
    }
    if (!has_baker(item.style_program.view())) continue;
    const auto bound = plan(document, frame, item.owner, item.style_program.view());
    if (!matches(item.style_program.view(), bound)) apply(item.style_program.edit(), bound);
  }
}
} // namespace

void bind_fx_bakes(const Document& authored, double frame, EvaluatedScene& scene) {
  // Bakes hold whole frames; a subframe (motion probe, shutter sample) evaluates live.
  const auto whole = std::round(frame);
  bind_scene(authored, std::abs(frame - whole) > 1e-9 ? std::nullopt : std::optional{static_cast<std::int64_t>(whole)}, scene, 0);
}
} // namespace vecto::core
