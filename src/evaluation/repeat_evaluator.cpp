#include "vecto/core/evaluator.hpp"

#include "effector_field_evaluator.hpp"
#include "generated_selection_evaluation.hpp"
#include "generated_draw_order.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <numeric>
#include <string>

namespace vecto::core {
namespace {

// Accumulate can multiply shapes (Grid Split, Symmetry) or path detail per iteration; stop
// before a runaway result rather than stalling the synchronous edit.
constexpr std::size_t kRepeatShapeBudget = 200'000;
constexpr std::size_t kRepeatElementBudget = 400'000;

std::size_t path_elements(const std::vector<DrawItem>& items) {
  std::size_t count{};
  for (const auto& item : items) count += item.path ? item.path->elements.size() : 0;
  return count;
}

// Binds one iteration to the walk's context, so the Fields its chain prepares read it.
class RepeatIterationScope final {
 public:
  RepeatIterationScope(const EvalContext*& slot, RepeatIteration iteration)
      : context_([&] {
          auto context = slot ? *slot : EvalContext{};
          context.repeat = iteration;
          return context;
        }()),
        binding_(slot, context_) {}

 private:
  EvalContext context_;
  EvalContextBinding binding_;
};

struct RepeatMember final {
  std::uint32_t iteration{};
  std::vector<DrawItem> items;
};

std::optional<Rect> world_bounds(const std::vector<DrawItem>& items) {
  std::optional<Rect> bounds;
  for (const auto& item : items) {
    const auto& box = item.transformed_bounds;
    if (box.empty()) continue;
    if (!bounds) { bounds = box; continue; }
    const double right = std::max(bounds->x + bounds->width, box.x + box.width);
    const double bottom = std::max(bounds->y + bounds->height, box.y + box.height);
    bounds->x = std::min(bounds->x, box.x);
    bounds->y = std::min(bounds->y, box.y);
    bounds->width = right - bounds->x;
    bounds->height = bottom - bounds->y;
  }
  return bounds;
}

}  // namespace

std::vector<DrawItem> RectangleEvaluator::apply_repeat(const Document& document,
    const GenerateModifierIntent& repeat, AffineTransform repeat_matrix, std::vector<DrawItem> source,
    const std::function<std::vector<DrawItem>(std::vector<DrawItem>, bool first)>& chain,
    std::optional<EvaluationWarning>& warning, std::optional<EvaluationWarning>& nonfatal_warning) {
  const auto& settings = repeat.repeat;
  const auto count = std::clamp<std::uint32_t>(settings.iterations, 1, kMaximumRepeatIterations);
  const bool keep_all = settings.output == RepeatOutput::all;
  std::vector<RepeatMember> members;
  std::vector<DrawItem> previous;
  std::size_t shapes{}, elements{};
  for (std::uint32_t iteration = 0; iteration < count; ++iteration) {
    std::vector<DrawItem> result;
    {
      const RepeatIterationScope scope(context_, {iteration, count, false});
      result = chain(settings.mode == RepeatMode::accumulate && iteration ? std::move(previous) : source, !iteration);
    }
    if (warning) return {};
    const bool last = iteration + 1 == count;
    const auto result_elements = path_elements(result);
    shapes += keep_all || last ? result.size() : 0;
    elements += keep_all || last ? result_elements : 0;
    if (result.size() > kRepeatShapeBudget || shapes > kRepeatShapeBudget ||
        result_elements > kRepeatElementBudget || elements > kRepeatElementBudget) {
      nonfatal_warning = EvaluationWarning{repeat.id, "Repeat stopped after " + std::to_string(iteration) +
          " iterations: the results exceed 200,000 shapes or 400,000 path segments", false};
      break;
    }
    const bool feeds = settings.mode == RepeatMode::accumulate && !last;
    if (keep_all || last) members.push_back({iteration, feeds ? result : std::move(result)});
    if (feeds) previous = std::move(result);
  }

  // Every kept iteration is one generated member; its Fields read the iteration identity.
  if (!members.empty() && !repeat.cloner_effectors.empty()) {
    const auto inverse_matrix = inverse(repeat_matrix);
    if (!inverse_matrix) {
      nonfatal_warning = EvaluationWarning{repeat.id, "Repeat Effectors need an invertible transform", false};
    } else {
      std::vector<AffineTransform> placements;
      std::vector<Rect> local_bounds;
      std::vector<std::uint32_t> iterations, indices(members.size());
      std::iota(indices.begin(), indices.end(), 0);
      for (const auto& member : members) {
        const auto bounds = world_bounds(member.items);
        const auto local = bounds ? transformed_bounds(*bounds, *inverse_matrix) : Rect{};
        const Point center{local.x + local.width * 0.5, local.y + local.height * 0.5};
        placements.push_back({1, 0, 0, 1, center.x, center.y});
        local_bounds.push_back({local.x - center.x, local.y - center.y, local.width, local.height});
        iterations.push_back(member.iteration);
      }
      const auto anchor = [&](std::uint32_t index, std::uint32_t, GeneratedMemberAnchor which) {
        return index < local_bounds.size() ? resolve_generated_member_anchor(local_bounds[index], std::nullopt, which)
                                           : Point{};
      };
      GeneratorEffectorContext context{repeat.cloner_effectors, repeat.cloner_components, 0, {}, anchor, {}, repeat.id};
      context.stable_members = iterations;
      context.stable_member_count = count;
      const auto* board = document.owning_artboard(repeat.id);
      const double fps = board ? document.timeline(board->id).fps : 0.0;
      const auto effected = [&] {
        const RepeatIterationScope scope(context_, {0, count, true});
        return evaluate_generator_effectors(eval_context(), document, context, *inverse_matrix, placements,
            indices, 1, appearance_probe_resolver(document, repeat.id), fps > 0 ? trim_frame_ / fps : 0.0,
            sound_audio_resolver());
      }();
      if (!effected.complete) {
        nonfatal_warning = EvaluationWarning{repeat.id, effected.warning.value_or("Repeat Effectors could not be evaluated"), false};
      } else {
        if (effected.warning) nonfatal_warning = EvaluationWarning{repeat.id, *effected.warning, false};
        std::vector<RepeatMember> effected_members;
        for (const auto& occurrence : effected.occurrences) {
          const auto index = occurrence.occurrence_index;
          if (index >= members.size()) continue;
          const auto placement_inverse = inverse(placements[index]).value_or(AffineTransform{});
          const auto delta = compose(repeat_matrix, compose(occurrence.transform,
              compose(placement_inverse, *inverse_matrix)));
          auto& member = effected_members.emplace_back(RepeatMember{members[index].iteration, std::move(members[index].items)});
          for (auto& item : member.items) {
            item.world_matrix = compose(delta, item.world_matrix);
            item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
            for (auto& scope : item.composite_scopes)
              if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
            apply_effector_appearance(item, occurrence);
            item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
            item.visual_bounds = padded(item.transformed_bounds, 1.0);
            if (item.appearance_resolved) update_appearance_visual_bounds(item);
            select_generated_member(item, repeat, index);
          }
        }
        members = std::move(effected_members);
      }
    }
  }

  // Later items draw on top. Last Behind places later iterations below earlier ones and
  // the source, the iteration before the first, on top.
  if (keep_all)
    for (auto& member : members)
      for (auto& item : member.items) { item.member_index = member.iteration; item.member_count = count; }
  const bool last_behind = settings.draw_order == RepeatDrawOrder::last_behind;
  if (last_behind) std::ranges::reverse(members);
  // The source is one more member of the stacking for the shared Draw Order sort.
  std::vector<std::vector<DrawItem>> stacking;
  stacking.reserve(members.size() + 1);
  if (settings.include_source && !last_behind) stacking.push_back(std::move(source));
  for (auto& member : members) stacking.push_back(std::move(member.items));
  if (settings.include_source && last_behind) stacking.push_back(std::move(source));
  std::vector<DrawOrderMember> keys;
  keys.reserve(stacking.size());
  for (const auto& items : stacking) {
    DrawOrderMember key;
    for (const auto& item : items) {
      if (!item.transformed_bounds.empty())
        key.bounds = key.bounds.empty() ? item.transformed_bounds : united(key.bounds, item.transformed_bounds);
      key.offset = item.member_draw_order;
    }
    keys.push_back(key);
  }
  auto order = generated_member_order(repeat.draw_order, keys, repeat.draw_order_seed);
  if (order.empty()) {
    order.resize(stacking.size());
    std::iota(order.begin(), order.end(), std::size_t{});
  }
  std::vector<DrawItem> output;
  std::size_t total{};
  for (const auto& items : stacking) total += items.size();
  output.reserve(total);
  for (const auto index : order)
    output.insert(output.end(), std::make_move_iterator(stacking[index].begin()),
                  std::make_move_iterator(stacking[index].end()));
  for (auto& item : output) item.member_draw_order = 0.0;
  select_generated_instances(output, repeat);
  return output;
}

}  // namespace vecto::core
