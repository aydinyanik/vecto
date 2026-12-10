#include "vecto/core/fx_graph_compile.hpp"

#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_image_effect.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

std::atomic<std::uint64_t> compiles{};

// One member of the graph being compiled.
struct Member final {
  std::uint32_t index{};
  bool active{};
  bool merge{};
  // Bypassed inside a Repeat zone: it keeps frame history, or it is an FX Baker.
  bool once_per_frame{};
  EffectType type{EffectType::unknown};
  RepeatIntent repeat{};
};
using Members = std::unordered_map<std::string, Member>;

// Shared schedules, keyed by wiring and member states. Bounded: cleared when full.
constexpr std::size_t kMaximumCachedSchedules = 256;
std::mutex cache_mutex;
std::unordered_map<std::string, std::shared_ptr<const EvaluatedFxGraph>> cache;

std::string schedule_key(const NodeGraphTag& graph, const Members& members) {
  std::string key;
  key.reserve(graph.nodes.size() * 128);
  for (const auto& node : graph.nodes) {
    // Value nodes and parameter sockets do not change the image schedule.
    if (!fx_graph_node_kind(node.kind)) continue;
    key += node.id.text();
    key += ':' + std::to_string(static_cast<int>(node.kind)) + ':';
    key += node.loop_partner.text();
    // Interpretation of sources and Image Outputs, and an output's Precision (section 14).
    if (image_source_node_kind(node.kind) || node.kind == PropertyGraphNodeKind::fx_output) {
      key += node.integer == 1 ? 'D' : 'C';
      key += node.boolean_values[1] ? '8' : '-';
    }
    const auto found = members.find(node.id.text());
    const auto type = found == members.end() ? EffectType::unknown : found->second.type;
    for (std::size_t port = 0; port < fx_graph_input_count(node.kind, type); ++port) {
      const auto& input = graph_input(node, port);
      key += input ? input->text() : std::string("-");
      key += graph_input_output(node, port);
      key += '|';
    }
    if (found != members.end()) {
      const auto& member = found->second;
      key += std::to_string(member.index);
      key += member.active ? '+' : '0';
      key += member.once_per_frame ? 'h' : '-';
      if (member.type == EffectType::fx_repeat) {
        key += std::to_string(member.repeat.iterations);
        key += member.repeat.output == RepeatOutput::all ? 'a' : 'l';
        key += member.repeat.include_source ? 's' : '-';
        key += member.repeat.draw_order == RepeatDrawOrder::last_on_top ? 't' : 'b';
      }
    }
    key += ';';
  }
  return key;
}

// Counts each slot's readers and last reader, and the most results held at once.
void finish_schedule(EvaluatedFxGraph& result) {
  const auto count = static_cast<std::size_t>(kFxSlotFirstStep) + result.steps.size();
  result.consumers.assign(count, 0);
  result.last_use.assign(count, 0);
  const auto read = [&](std::int32_t slot, std::uint32_t at) {
    if (slot < 0) return;
    ++result.consumers[static_cast<std::size_t>(slot)];
    result.last_use[static_cast<std::size_t>(slot)] = at;
  };
  for (std::uint32_t at = 0; at < result.steps.size(); ++at)
    for (const auto slot : result.steps[at].inputs) read(slot, at);
  const auto end = static_cast<std::uint32_t>(result.steps.size());
  read(result.output, end);
  if (result.output_masked) {
    read(result.output_mask, end);
    read(kFxSlotInput, end);
  }
  // The renderer holds the container's input surface and every step result until its
  // last reader runs; the object original is an image it never holds.
  std::unordered_set<std::int32_t> held;
  if (result.consumers[kFxSlotInput]) held.insert(kFxSlotInput);
  std::uint32_t peak = static_cast<std::uint32_t>(held.size());
  for (std::uint32_t at = 0; at < result.steps.size(); ++at) {
    const auto& step = result.steps[at];
    for (const auto slot : step.inputs)
      if (slot >= 0 && slot != kFxSlotOriginal && result.last_use[static_cast<std::size_t>(slot)] == at) held.erase(slot);
    if (result.consumers[static_cast<std::size_t>(step.output)]) held.insert(step.output);
    peak = std::max(peak, static_cast<std::uint32_t>(held.size()));
  }
  result.peak_retained = peak;
}

class Compiler final {
 public:
  Compiler(const NodeGraphTag& graph, const Members& members) : graph_(graph), members_(members) {
    for (const auto& node : graph_.nodes) {
      if (node.kind != PropertyGraphNodeKind::fx_repeat_begin) continue;
      for (const auto& id : fx_graph_zone_nodes(graph_, node)) zone_of_[id.text()] = &node;
    }
  }

  EvaluatedFxGraph run() {
    const auto output = std::ranges::find(graph_.nodes, PropertyGraphNodeKind::fx_output, &PropertyGraphNode::kind);
    if (output != graph_.nodes.end()) {
      result_.output = resolve(*output, 0, {});
      if (graph_input(*output, 1)) {
        result_.output_masked = true;
        result_.output_mask = resolve(*output, 1, {});
      }
      // An object graph's Image Output (procedural-materials.md 14.2-14.3).
      result_.output_data = image_output_interpretation(*output) == ImageOutputInterpretation::data;
      result_.output_eight_bit = image_output_precision(*output) == ImageOutputPrecision::bits8;
      result_.output_shows_data = result_.output_data || data(result_.output);
      result_.output_rgb = image_output_rgb(*output);
    }
    finish();
    return std::move(result_);
  }

 private:
  // One pass of a Repeat zone (an empty `begin` outside zones).
  struct Pass final {
    const PropertyGraphNode* begin{};
    std::uint32_t index{};
    std::uint32_t count{1};
    std::int32_t image{kFxSlotTransparent};
    std::int32_t previous{kFxSlotTransparent};
  };

  const PropertyGraphNode* node(const Uuid& id) const noexcept {
    const auto found = std::ranges::find(graph_.nodes, id, &PropertyGraphNode::id);
    return found == graph_.nodes.end() ? nullptr : &*found;
  }
  const Member* member(const PropertyGraphNode& node) const noexcept {
    const auto found = members_.find(node.id.text());
    return found == members_.end() ? nullptr : &found->second;
  }
  std::size_t input_count(const PropertyGraphNode& node) const noexcept {
    const auto* state = member(node);
    return fx_graph_input_count(node.kind, state ? state->type : EffectType::unknown);
  }
  const PropertyGraphNode* zone_of(const PropertyGraphNode& value) const noexcept {
    const auto found = zone_of_.find(value.id.text());
    return found == zone_of_.end() ? nullptr : found->second;
  }
  // The pass `value` runs in when read from `pass`: nodes outside the zone run once.
  static Pass outside() noexcept { return {}; }
  Pass pass_for(const PropertyGraphNode& value, const Pass& pass) const noexcept {
    return pass.begin && zone_of(value) == pass.begin ? pass : outside();
  }

  // How many filters run before `node`'s output exists (bypassed members count none).
  std::uint32_t depth(const PropertyGraphNode& value) {
    if (const auto known = depths_.find(value.id.text()); known != depths_.end()) return known->second;
    depths_[value.id.text()] = 0;  // guards a malformed cycle
    std::uint32_t deepest{};
    const auto* state = member(value);
    const auto ports = state && !state->active ? std::size_t{1} : input_count(value);
    for (std::size_t port = 0; port < ports; ++port)
      if (const auto& input = graph_input(value, port))
        if (const auto* source = node(*input)) deepest = std::max(deepest, depth(*source));
    const auto own = deepest + (state && state->active ? 1U : 0U);
    depths_[value.id.text()] = own;
    return own;
  }

  // The slot holding `value`'s input at `port`, read in `pass`.
  std::int32_t resolve(const PropertyGraphNode& value, std::size_t port, const Pass& pass) {
    const auto& input = graph_input(value, port);
    const auto* source = input ? node(*input) : nullptr;
    if (!source) return kFxSlotTransparent;
    const auto output = graph_input_output(value, port);
    if (source->kind == PropertyGraphNodeKind::fx_input)
      return output == kFxGraphOriginal ? kFxSlotOriginal : kFxSlotInput;
    if (source->kind == PropertyGraphNodeKind::fx_repeat_begin) {
      if (pass.begin == source) return output == kFxGraphRepeatPrevious ? pass.previous : pass.image;
      // Read outside its passes (refused when editing): the zone's input.
      return resolve(*source, 0, outside());
    }
    return produce(*source, pass_for(*source, pass));
  }

  // The slot `value` writes in `pass`, scheduling it (and its inputs) the first time.
  std::int32_t produce(const PropertyGraphNode& value, const Pass& pass) {
    auto key = value.id.text();
    if (pass.begin) key += '#' + std::to_string(pass.index);
    if (const auto known = slots_.find(key); known != slots_.end()) return known->second;
    slots_[key] = kFxSlotTransparent;  // guards a malformed cycle
    const auto* state = member(value);
    std::int32_t slot = kFxSlotTransparent;
    if (state && state->type == EffectType::fx_repeat) {
      slot = produce_zone(value, *state, pass);
    } else if (state && (!state->active || (pass.begin && state->once_per_frame))) {
      // A bypassed filter passes its primary input (Merge: Back) through.
      slot = resolve(value, 0, pass);
    } else if (state) {
      FxGraphStep step;
      step.member = value.id;
      step.effect = state->index;
      step.merge = state->merge;
      step.choose = state->type == EffectType::fx_switch;
      if (pass.begin) {
        step.pass = pass.index;
        step.passes = pass.count;
        step.path = enter_fx_pass({}, pass.index, pass.count).path;
      }
      // Depth-first, the deeper branch first (ties keep port order).
      const auto ports = input_count(value);
      step.inputs.assign(ports, kFxSlotTransparent);
      std::vector<std::pair<std::uint32_t, std::size_t>> order;
      for (std::size_t port = 0; port < ports; ++port) {
        const auto& input = graph_input(value, port);
        const auto* source = input ? node(*input) : nullptr;
        if (input) step.connected |= 1U << port;
        order.emplace_back(source ? depth(*source) : 0U, port);
      }
      std::ranges::stable_sort(order, std::ranges::greater{}, &std::pair<std::uint32_t, std::size_t>::first);
      for (const auto& [deep, port] : order) step.inputs[port] = resolve(value, port, pass);
      // A source draws Color or Data as it declares; other steps inherit their primary input's.
      const bool source = object_graph_source_effect(state->type);
      step.data_source = source && image_source_interpretation(value) == ImageOutputInterpretation::data;
      // Combine Channels packs its inputs' numbers into one Color image (procedural-materials.md 4.1).
      const bool packs = state->type == EffectType::combine_channels;
      step.packs = packs;
      step.data = step.data_source || (!source && !packs && data(step.input(0)));
      slot = push(std::move(step));
    }
    slots_[key] = slot;
    return slot;
  }

  // Whether `slot` holds a Data image: the container's input and the object's original are Color.
  bool data(std::int32_t slot) const noexcept {
    return slot >= kFxSlotFirstStep && result_.steps[static_cast<std::size_t>(slot - kFxSlotFirstStep)].data;
  }

  std::int32_t push(FxGraphStep step) {
    step.output = kFxSlotFirstStep + static_cast<std::int32_t>(result_.steps.size());
    const auto slot = step.output;
    result_.steps.push_back(std::move(step));
    return slot;
  }

  // A Repeat zone closed by `end`: its passes, then Collect Passes when kept.
  std::int32_t produce_zone(const PropertyGraphNode& end, const Member& state, const Pass& outer) {
    const auto* begin = fx_graph_repeat_partner(graph_, end);
    if (!begin || outer.begin) return kFxSlotTransparent;  // malformed or nested: refused when editing
    const auto input = resolve(*begin, 0, outer);
    if (!state.active) return input;
    auto count = std::clamp<std::uint32_t>(state.repeat.iterations, 1, kMaximumRepeatIterations);
    // The Style's stage budget counts every pass of the zone's active filters.
    std::uint32_t body{};
    for (const auto& [id, zone] : zone_of_) {
      if (zone != begin) continue;
      const auto found = members_.find(id);
      if (found != members_.end() && found->second.active && !found->second.once_per_frame) ++body;
    }
    const auto used = static_cast<std::uint32_t>(result_.steps.size());
    if (body && used + body * count > kMaximumFxRepeatStages)
      count = std::max<std::uint32_t>(1, (kMaximumFxRepeatStages - std::min(used, kMaximumFxRepeatStages)) / body);
    const bool collect = state.repeat.output == RepeatOutput::all;
    // Passes that neither feed the next nor are kept are skipped: only the last one shows.
    const bool chained = std::ranges::any_of(graph_.nodes, [&](const PropertyGraphNode& node) {
      for (std::size_t port = 0; port < std::min(node.inputs.size(), kFxGraphMaxInputs); ++port)
        if (node.inputs[port] == begin->id && graph_input_output(node, port) == kFxGraphRepeatPrevious) return true;
      return false;
    });
    const auto first = collect || chained ? 0U : count - 1;
    std::int32_t kept = collect && state.repeat.include_source ? input : kFxSlotTransparent;
    std::int32_t previous = input;
    for (std::uint32_t index = first; index < count; ++index) {
      const Pass pass{begin, index, count, input, previous};
      const auto result = resolve(end, 0, pass);
      previous = result;
      if (!collect) continue;
      if (kept == kFxSlotTransparent) {
        kept = result;
        continue;
      }
      FxGraphStep step;
      step.member = end.id;
      step.effect = state.index;
      step.collect = true;
      const bool on_top = state.repeat.draw_order == RepeatDrawOrder::last_on_top;
      step.inputs = {on_top ? kept : result, on_top ? result : kept};
      step.connected = 3;
      step.data = data(step.inputs[0]);
      kept = push(std::move(step));
    }
    return collect ? kept : previous;
  }

  void finish() { finish_schedule(result_); }

  const NodeGraphTag& graph_;
  const Members& members_;
  EvaluatedFxGraph result_;
  std::unordered_map<std::string, const PropertyGraphNode*> zone_of_;
  std::unordered_map<std::string, std::uint32_t> depths_;
  std::unordered_map<std::string, std::int32_t> slots_;
};

std::shared_ptr<const EvaluatedFxGraph> schedule(const NodeGraphTag& graph, const Members& members) {
  auto key = schedule_key(graph, members);
  {
    const std::scoped_lock lock(cache_mutex);
    if (const auto found = cache.find(key); found != cache.end()) return found->second;
  }
  auto compiled = std::make_shared<const EvaluatedFxGraph>(Compiler(graph, members).run());
  compiles.fetch_add(1, std::memory_order_relaxed);
  const std::scoped_lock lock(cache_mutex);
  if (cache.size() >= kMaximumCachedSchedules) cache.clear();
  return cache.emplace(std::move(key), std::move(compiled)).first->second;
}

void deactivate(EvaluatedEffect& effect) {
  effect.enabled = false;
  effect.temporal_ready = false;
  effect.temporal_motion = {};
}

// Palette-mode Dither reads the nearest Color Palette along its primary input. A Palette
// whose only reader is the Dither right after it passes the original tones through.
void bind_palettes(const EvaluatedFxGraph& graph, std::vector<EvaluatedEffect>& effects) {
  for (const auto& step : graph.steps) {
    auto& dither = effects[step.effect];
    if (step.merge || step.collect || step.choose || dither.type != EffectType::dither ||
        dither.dither.color_mode != DitherColorMode::palette) continue;
    bool adjacent = true;
    for (auto slot = step.input(0); slot >= kFxSlotFirstStep;) {
      const auto& source = graph.steps[static_cast<std::size_t>(slot - kFxSlotFirstStep)];
      auto& upstream = effects[source.effect];
      if (!source.merge && !source.collect && !source.choose && upstream.type == EffectType::color_palette) {
        dither.palette = upstream.palette;
        dither.palette_available = true;
        if (adjacent && graph.consumers[static_cast<std::size_t>(slot)] == 1) upstream.palette_source_only = true;
        break;
      }
      adjacent = false;
      slot = source.input(0);
    }
  }
}

}  // namespace

std::uint64_t fx_graph_compile_count() noexcept {
  return compiles.load(std::memory_order_relaxed);
}

namespace {

EvaluatedFxGraph cut_at_input(const EvaluatedFxGraph& graph, std::size_t member) {
  EvaluatedFxGraph cut;
  const auto target = graph.steps[member].input(0);
  // Marks every step the member's primary input needs, walking back along all wires.
  std::vector<bool> needed(graph.steps.size());
  std::vector<std::int32_t> pending{target};
  while (!pending.empty()) {
    const auto slot = pending.back();
    pending.pop_back();
    if (slot < kFxSlotFirstStep) continue;
    const auto index = static_cast<std::size_t>(slot - kFxSlotFirstStep);
    if (index >= graph.steps.size() || needed[index]) continue;
    needed[index] = true;
    for (const auto input : graph.steps[index].inputs) pending.push_back(input);
  }
  // Keeps the needed steps in schedule order and renumbers their result slots.
  std::vector<std::int32_t> slots(static_cast<std::size_t>(kFxSlotFirstStep) + graph.steps.size(), kFxSlotTransparent);
  slots[kFxSlotInput] = kFxSlotInput;
  slots[kFxSlotOriginal] = kFxSlotOriginal;
  const auto renumber = [&](std::int32_t slot) {
    return slot < 0 ? kFxSlotTransparent : slots[static_cast<std::size_t>(slot)];
  };
  for (std::size_t index = 0; index < graph.steps.size(); ++index) {
    if (!needed[index]) continue;
    auto step = graph.steps[index];
    for (auto& input : step.inputs) input = renumber(input);
    step.output = kFxSlotFirstStep + static_cast<std::int32_t>(cut.steps.size());
    slots[static_cast<std::size_t>(graph.steps[index].output)] = step.output;
    cut.steps.push_back(std::move(step));
  }
  cut.output = renumber(target);
  finish_schedule(cut);
  return cut;
}

struct CutEntry final {
  std::weak_ptr<const EvaluatedFxGraph> source;
  std::shared_ptr<const EvaluatedFxGraph> cut;
};
std::mutex cut_mutex;
std::unordered_map<std::string, CutEntry> cuts;

}  // namespace

std::shared_ptr<const EvaluatedFxGraph> fx_graph_input_schedule(const std::shared_ptr<const EvaluatedFxGraph>& graph,
                                                                 const Uuid& member) {
  if (!graph) return nullptr;
  const auto step = std::ranges::find(graph->steps, member, &FxGraphStep::member);
  if (step == graph->steps.end() || step->merge) return nullptr;
  auto key = std::to_string(reinterpret_cast<std::uintptr_t>(graph.get())) + ':' + member.text();
  const std::scoped_lock lock(cut_mutex);
  if (const auto found = cuts.find(key); found != cuts.end() && found->second.source.lock() == graph)
    return found->second.cut;
  if (cuts.size() >= kMaximumCachedSchedules) cuts.clear();
  auto cut = std::make_shared<const EvaluatedFxGraph>(
      cut_at_input(*graph, static_cast<std::size_t>(step - graph->steps.begin())));
  cuts[std::move(key)] = {graph, cut};
  return cut;
}

void compile_fx_graphs(const StyleDefinitionIntent& definition, std::vector<EvaluatedEffect>& effects) {
  if (effects.size() != definition.effects.size()) return;
  for (std::size_t at = 0; at < effects.size(); ++at) {
    if (effects[at].type != EffectType::fx_graph) continue;
    const auto& authored = definition.effects[at];
    auto& container = effects[at];
    Members members;
    for (std::uint32_t index = 0; index < effects.size(); ++index) {
      const auto& effect = effects[index];
      if (effect.group != container.effect || effect.type == EffectType::mask) continue;
      const bool merge = effect.type == EffectType::merge;
      // Object graph sources reach here only from object graphs (graph_image_program.cpp).
      const bool allowed = fx_graph_only_effect(effect.type) || fx_graph_node_effect(effect.type) ||
                           object_graph_source_effect(effect.type);
      const bool once = fx_keeps_frame_history(effect) || effect.type == EffectType::fx_baker;
      members.emplace(effect.effect.text(),
                      Member{index, allowed && effect.enabled, merge, once, effect.type, effect.repeat});
    }
    std::unordered_set<std::string> scheduled;
    if (container.enabled) {
      container.fx_graph = schedule(*authored.graph, members);
      for (const auto& step : container.fx_graph->steps) {
        scheduled.insert(step.member.text());
        if (step.merge || step.collect) continue;
        auto& member = effects[step.effect];
        member.fx_graph_side_inputs = step.connected >> 1U;
        // Combine Channels reads a Data input as one number, a Color input as you see it.
        member.fx_graph_data_inputs = 0;
        if (member.type == EffectType::combine_channels)
          for (std::size_t port = 0; port < step.inputs.size(); ++port) {
            const auto slot = step.inputs[port];
            const auto& steps = container.fx_graph->steps;
            if (slot >= kFxSlotFirstStep && steps[static_cast<std::size_t>(slot - kFxSlotFirstStep)].data)
              member.fx_graph_data_inputs |= 1U << port;
          }
        // Frame-history filters render their input at other frames; Surface Map frosts what
        // the nearest Rain Drops feeding it sees.
        // An FX Baker stores what reaches it.
        if (fx_keeps_frame_history(member) || member.type == EffectType::video_denoise ||
            member.type == EffectType::surface_map || member.type == EffectType::fx_baker)
          member.fx_graph_input = fx_graph_input_schedule(container.fx_graph, step.member);
      }
      bind_palettes(*container.fx_graph, effects);
    }
    for (const auto& [id, member] : members)
      if (!scheduled.contains(id)) deactivate(effects[member.index]);
  }
}

void bind_fx_graph_pass_values(const StyleDefinitionIntent& definition, std::span<const AnimationSample> overrides,
                               std::vector<EvaluatedEffect>& effects) {
  // Per member and pass, the values its pass writer wrote, applied as ordinary values.
  std::map<std::pair<std::string, std::uint32_t>, std::vector<AnimationSample>> passes;
  for (const auto& sample : overrides) {
    if (sample.owner != definition.id) continue;
    const auto writer = fx_graph_pass_writer_of(sample.track);
    if (!writer) continue;
    auto value = sample;
    value.track = {};
    passes[{writer->member.text(), writer->pass}].push_back(std::move(value));
  }
  if (passes.empty()) return;
  for (const auto& [key, samples] : passes) {
    const Uuid member{key.first};
    const auto evaluated = std::ranges::find(effects, member, &EvaluatedEffect::effect);
    const auto authored = std::ranges::find(definition.effects, member, &EffectEntry::id);
    if (evaluated == effects.end() || authored == definition.effects.end() || !evaluated->group) continue;
    const auto container = std::ranges::find(effects, *evaluated->group, &EvaluatedEffect::effect);
    if (container == effects.end() || !container->fx_graph) continue;
    // The pass's step names its path; skipped passes have none.
    const auto step = std::ranges::find_if(container->fx_graph->steps, [&](const FxGraphStep& candidate) {
      return candidate.member == member && candidate.path && candidate.pass == key.second;
    });
    if (step == container->fx_graph->steps.end()) continue;
    StyleDefinitionIntent scratch;
    scratch.id = definition.id;
    scratch.effects = {*authored};
    if (auto applied = fx_graph_overridden_definition(scratch, samples))
      pass_slot(*evaluated, step->path).settings = std::make_shared<const EffectEntry>(std::move(applied->effects.front()));
  }
}

std::optional<Uuid> cut_fx_graph_at_input(std::vector<EvaluatedEffect>& effects,
                                          std::vector<EvaluatedEffect>::iterator at, const EvaluatedEffect& echo) {
  const auto container = echo.group && echo.fx_graph_input
      ? std::ranges::find(effects, *echo.group, &EvaluatedEffect::effect) : effects.end();
  if (container == effects.end() || container->type != EffectType::fx_graph) {
    effects.erase(at, effects.end());
    return std::nullopt;
  }
  const auto id = container->effect;
  const auto& cut = *echo.fx_graph_input;
  // Members the cut does not run are inactive, so item-wide scans ignore them.
  for (auto& e : effects)
    if (e.group == id && e.type != EffectType::mask &&
        std::ranges::none_of(cut.steps, [&](const FxGraphStep& step) { return step.member == e.effect; }))
      e.enabled = false;
  auto& graph = *container;
  graph.fx_graph = echo.fx_graph_input;
  graph.enabled = true;
  graph.group_composition = EffectGroupComposition::replace;
  graph.group_opacity = 1;
  graph.opacity = 1;
  graph.blend_mode = EffectBlendMode::normal;
  std::erase_if(graph.parameter_maps, [](const auto& map) { return map.property == "opacity"; });
  const auto after = std::find_if(container + 1, effects.end(), [&](const EvaluatedEffect& e) { return e.group != id; });
  effects.erase(after, effects.end());
  return id;
}

}  // namespace vecto::core
