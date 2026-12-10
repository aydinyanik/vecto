#include "skia_fx_branch_cache.hpp"

#include "skia_effect_cache_key.hpp"
#include "skia_render_caches.hpp"

#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluated_fx_graph.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/fx_repeat.hpp"

#include "include/core/SkImage.h"

#include <bit>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>

namespace vecto::renderer::detail {

// One kept step: what its result was made from, and the result when it is kept.
struct FxBranchEntry final {
  std::string key;
  core::EvaluatedEffect settings;  // without retained scenes, which `scenes` stands for
  std::vector<std::weak_ptr<const core::EvaluatedScene>> scenes;
  std::vector<std::uint64_t> inputs;
  int bits{};  // the storage of `image` (core::fx_graph_kept_bits)
  std::uint64_t generation{};
  sk_sp<SkImage> image;
  core::Rect frame;  // the owner-local raster `image` was drawn in
  std::size_t bytes{};
};

namespace {

// Kept results across all graphs drawn on one GPU context.
constexpr std::size_t kBudgetBytes = std::size_t{256} << 20;
constexpr std::size_t kMaximumEntries = 4096;

struct FxBranchCache final {
  std::list<FxBranchEntry> entries;  // most recently used first
  std::unordered_map<std::string, std::list<FxBranchEntry>::iterator> index;
  std::size_t bytes{};
  std::uint64_t generations{};
  // Draws in progress (a source scene can draw another graph): entries are only dropped
  // when none holds them.
  std::uint32_t active{};
};

FxBranchCache& cache() { return render_caches().get<FxBranchCache>(); }

std::string entry_key(const FxBranchFrame& frame, const core::FxGraphStep& step) {
  std::string key = frame.owner.text();
  key += '|';
  key += step.member.text();
  key += '|' + std::to_string(step.path);
  key += '|' + std::to_string(frame.scale) + '|' + std::to_string(static_cast<int>(frame.quality));
  return key;
}

// Settings that change from frame to frame by themselves, or read other frames: never kept.
bool varies_by_itself(const core::EvaluatedEffect& effect) {
  return core::fx_keeps_frame_history(effect) || effect.fx_graph_input || !effect.temporal_samples.empty() ||
         !effect.temporal_motion.empty() || effect.temporal_geometry || effect.datamosh_source ||
         !effect.lens_flare_occluder_scenes.empty();
}

core::EvaluatedEffect stripped(const core::EvaluatedEffect& effect) {
  auto value = effect;
  for (const auto member : kEffectSceneMembers) (value.*member).reset();
  return value;
}

std::vector<std::weak_ptr<const core::EvaluatedScene>> scenes_of(const core::EvaluatedEffect& effect) {
  std::vector<std::weak_ptr<const core::EvaluatedScene>> scenes;
  for (const auto member : kEffectSceneMembers) scenes.emplace_back(effect.*member);
  return scenes;
}

bool same_scenes(const std::vector<std::weak_ptr<const core::EvaluatedScene>>& kept, const core::EvaluatedEffect& effect) {
  if (kept.size() != kEffectSceneMembers.size()) return false;
  for (std::size_t index = 0; index < kept.size(); ++index) {
    const auto& live = effect.*kEffectSceneMembers[index];
    const auto& stored = kept[index];
    if (!live) {
      if (stored.lock()) return false;
      continue;
    }
    if (stored.owner_before(live) || live.owner_before(stored)) return false;
  }
  return true;
}

void forget(FxBranchCache& cache, std::list<FxBranchEntry>::iterator entry) {
  cache.bytes -= entry->bytes;
  cache.index.erase(entry->key);
  cache.entries.erase(entry);
}

}  // namespace

FxBranchReuse::FxBranchReuse(const FxBranchFrame& frame, const core::EvaluatedFxGraph& graph,
                             const std::vector<core::EvaluatedEffect>& effects)
    : frame_(frame) {
  auto& kept = cache();
  ++kept.active;
  const auto steps = graph.steps.size();
  entries_.resize(steps);
  has_entry_.assign(steps, false);
  keeps_.assign(steps, false);
  const auto slots = static_cast<std::size_t>(core::kFxSlotFirstStep) + steps;
  // A slot's generation names its content; zero marks content that is never kept (the
  // container's input and the object's original, and whatever reads them).
  std::vector<std::uint64_t> generation(slots, 0);
  std::vector<bool> varies(slots, false);
  varies[core::kFxSlotInput] = true;
  varies[core::kFxSlotOriginal] = true;
  // Results where branches meet: inputs of steps reading two or more images, and the result
  // reaching Output.
  std::vector<bool> joins(slots, false);
  for (const auto& step : graph.steps)
    if (std::popcount(step.connected) >= 2)
      for (const auto slot : step.inputs)
        if (slot >= core::kFxSlotFirstStep) joins[static_cast<std::size_t>(slot)] = true;
  core::EvaluatedEffect scratch;
  for (std::uint32_t at = 0; at < steps; ++at) {
    const auto& step = graph.steps[at];
    const auto output = static_cast<std::size_t>(step.output);
    const auto* shared = core::fx_graph_step_effect(effects, step);
    if (step.choose) {
      // A Switch passes one input on: its result is that input's.
      const auto chosen = step.input(core::fx_graph_switch_port(effects, step));
      if (chosen < 0) continue;
      generation[output] = generation[static_cast<std::size_t>(chosen)];
      varies[output] = varies[static_cast<std::size_t>(chosen)];
      continue;
    }
    bool volatile_input{};
    std::vector<std::uint64_t> inputs;
    for (const auto slot : step.inputs) {
      inputs.push_back(slot < 0 ? 0 : generation[static_cast<std::size_t>(slot)]);
      volatile_input = volatile_input || (slot >= 0 && varies[static_cast<std::size_t>(slot)]);
    }
    const auto* effect = shared ? &core::pass_view(*shared, step.path, scratch) : nullptr;
    if (!effect || volatile_input || varies_by_itself(*effect)) {
      varies[output] = true;
      continue;
    }
    auto key = entry_key(frame, step);
    auto settings = stripped(*effect);
    const auto bits = core::fx_graph_kept_bits(graph, step);
    auto found = kept.index.find(key);
    if (found != kept.index.end()) {
      auto entry = found->second;
      kept.entries.splice(kept.entries.begin(), kept.entries, entry);
      if (!(entry->settings == settings) || !same_scenes(entry->scenes, *effect) || entry->inputs != inputs ||
          entry->bits != bits) {
        entry->settings = std::move(settings);
        entry->scenes = scenes_of(*effect);
        entry->inputs = std::move(inputs);
        entry->bits = bits;
        entry->generation = ++kept.generations;
        kept.bytes -= entry->bytes;
        entry->bytes = 0;
        entry->image.reset();
      }
      entries_[at] = entry;
    } else {
      kept.entries.push_front(FxBranchEntry{key, std::move(settings), scenes_of(*effect), std::move(inputs), bits,
                                            ++kept.generations, nullptr, {}, 0});
      kept.index.emplace(std::move(key), kept.entries.begin());
      entries_[at] = kept.entries.begin();
    }
    has_entry_[at] = true;
    generation[output] = entries_[at]->generation;
    // The result reaching Output is kept too, so the canvas switches back to an unchanged
    // output (procedural-materials.md 6.1) without running its nodes again.
    keeps_[at] = joins[output] || step.output == graph.output;
  }
}

FxBranchReuse::~FxBranchReuse() {
  auto& kept = cache();
  if (--kept.active > 0) return;
  // Least recently used first.
  while ((kept.bytes > kBudgetBytes || kept.entries.size() > kMaximumEntries) && !kept.entries.empty())
    forget(kept, std::prev(kept.entries.end()));
}

namespace {
// A kept frame's offset in pixels, or nullopt when it is not a whole number of them.
std::optional<std::pair<int, int>> pixel_offset(const core::Rect& kept, const FxBranchFrame& frame) {
  const double x = (kept.x - frame.bounds.x) * frame.scale;
  const double y = (kept.y - frame.bounds.y) * frame.scale;
  constexpr double kTolerance = 1e-3;
  if (std::abs(x - std::round(x)) > kTolerance || std::abs(y - std::round(y)) > kTolerance) return std::nullopt;
  return std::pair{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))};
}
}  // namespace

sk_sp<SkImage> FxBranchReuse::reused(std::uint32_t at) const {
  if (at >= entries_.size() || !has_entry_[at] || !keeps_[at] || !entries_[at]->image) return nullptr;
  return pixel_offset(entries_[at]->frame, frame_) ? entries_[at]->image : nullptr;
}

std::pair<int, int> FxBranchReuse::offset(std::uint32_t at) const {
  if (at >= entries_.size() || !has_entry_[at]) return {};
  return pixel_offset(entries_[at]->frame, frame_).value_or(std::pair{0, 0});
}

bool FxBranchReuse::keeps(std::uint32_t at) const noexcept {
  return at < keeps_.size() && keeps_[at];
}

sk_sp<SkImage> kept_fx_branch_result(const core::Uuid& owner, const core::Uuid& member) {
  const auto prefix = owner.text() + '|' + member.text() + '|';
  for (const auto& entry : cache().entries)
    if (entry.image && entry.key.starts_with(prefix)) return entry.image;
  return nullptr;
}

void FxBranchReuse::keep(std::uint32_t at, sk_sp<SkImage> result) {
  if (!keeps(at) || !result) return;
  auto& kept = cache();
  auto& entry = *entries_[at];
  kept.bytes -= entry.bytes;
  entry.bytes = result->imageInfo().computeMinByteSize();
  entry.image = std::move(result);
  entry.frame = frame_.bounds;
  kept.bytes += entry.bytes;
}

}  // namespace vecto::renderer::detail
