#include "motion_blur_deformation.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

// Snapshots a tag takes over its copies' span at Preview and Final quality (Anchored).
constexpr std::int32_t kCopySnapshotCells = 16;

// A snapshot's picture placed in the stage: where it stands and what it covers there.
struct PlacedSnapshot final {
  std::shared_ptr<const DrawItem> item;
  AffineTransform placement{};
  Rect bounds;
  bool absent{};
};

}  // namespace

Rect captured_picture_bounds(const DrawItem& copy) {
  const auto geometry = copy.path ? copy.path->bounds : copy.local_bounds;
  Rect local = geometry;
  const auto stroke = [&](const EvaluatedAppearanceEntry& entry) {
    if (entry.kind != AppearanceEntryKind::stroke) return;
    const double reach = stroke_outward_extent(entry);
    // Zero-extent open paths still have a nonzero painted stroke footprint.
    local = united(local, Rect{geometry.x - reach, geometry.y - reach,
                               geometry.width + 2 * reach, geometry.height + 2 * reach});
  };
  for (const auto& entry : copy.appearance_program)
    if (!entry.tag) stroke(entry);
  for (const auto& program : copy.style_program) {
    for (const auto& entry : program.entries) stroke(entry);
    for (const auto& fx : program.effects) local = effect_visual_bounds(local, fx, {});
  }
  return local;
}

std::int32_t deformation_wanted_steps(const DeformationPlan& plan) noexcept {
  return plan.copies ? kCopySnapshotCells : plan.effect->motion_blur_samples;
}

bool deformation_taps_at_snapshots(const DeformationPlan& plan) noexcept {
  return plan.copies || plan.steps == plan.effect->motion_blur_samples;
}

void plan_deformation_snapshots(DeformationPlan& plan, std::int32_t step_limit) {
  plan.steps = std::max(1, std::min(deformation_wanted_steps(plan), step_limit));
  plan.times.clear();
  if (!plan.copies) {
    plan.first_cell = 0;
    plan.cell = plan.duration / plan.steps;
    for (std::int32_t step = 0; step < plan.steps; ++step)
      plan.times.push_back(plan.begin + plan.duration * (step + 0.5) / plan.steps);
    return;
  }
  // The copies' windows slide from the nearest one, centred on the current frame, to the
  // farthest one, a whole shutter wide and a whole alignment away (FX-009, Anchored).
  const double alignment = plan.effect->motion_blur_alignment;
  const double strength = std::abs(alignment);
  const double near_edge = plan.duration * (1 - strength) / 2;
  const double far_edge = plan.duration * (strength + 0.5);
  const double low = alignment > 0 ? -near_edge : -far_edge;
  const double high = alignment > 0 ? far_edge : near_edge;
  plan.cell = (high - low) / plan.steps;
  // Grid points are whole cells away from the current frame, which is one of them: the
  // nearest copy then shows the object exactly where it is.
  plan.first_cell = static_cast<std::int32_t>(std::ceil(low / plan.cell - 1e-9));
  const auto last_cell = static_cast<std::int32_t>(std::floor(high / plan.cell + 1e-9));
  for (std::int32_t cell = plan.first_cell; cell <= last_cell; ++cell)
    plan.times.push_back(cell == 0 ? plan.frame : plan.frame + cell * plan.cell);
}

DeformationBudget plan_deformation_budget(std::vector<DeformationPlan>& plans, bool interactive) {
  // Every distinct snapshot time is one evaluation of the artboard.
  const std::size_t time_budget = interactive ? 8 : 64;
  std::int32_t wanted{1};
  for (const auto& plan : plans) wanted = std::max(wanted, deformation_wanted_steps(plan));
  std::int32_t step_limit = std::min(interactive ? 4 : 128, wanted);
  DeformationBudget budget;
  const auto plan_all = [&] {
    budget.times.clear();
    for (auto& plan : plans) {
      plan_deformation_snapshots(plan, step_limit);
      const bool current_is_known = deformation_taps_at_snapshots(plan);
      for (const double time : plan.times)
        if (!current_is_known || time != plan.frame) budget.times.push_back(time);
    }
    std::ranges::sort(budget.times);
    const auto repeated = std::ranges::unique(budget.times);
    budget.times.erase(repeated.begin(), repeated.end());
  };
  plan_all();
  while (budget.times.size() > time_budget && step_limit > 1) {
    --step_limit;
    plan_all();
  }
  // Still too many tags with their own shutters: the steps left over show the current picture.
  const bool over_budget = budget.times.size() > time_budget;
  if (over_budget) budget.times.resize(time_budget);
  // Fewer steps while interacting are by design; they converge once that ends.
  budget.reduced = over_budget || (!interactive && std::ranges::any_of(plans, [](const DeformationPlan& plan) {
    return plan.steps < deformation_wanted_steps(plan);
  }));
  return budget;
}

void append_deformation_exposure(const DeformationPlan& plan, const DrawItem& current, Rect input,
                                 const std::vector<DeformationSnapshot>& snapshots,
                                 const DeformationPoses& poses) {
  auto& effect = *plan.effect;
  const auto taps = effect.motion_blur_samples;
  const double weight = 1.0 / taps;
  const auto current_inverse = inverse(current.world_matrix);
  for (std::int32_t step = 0, tap = 0; step < plan.steps; ++step) {
    const auto& snapshot = snapshots[static_cast<std::size_t>(step)];
    const Rect picture = snapshot.item ? captured_picture_bounds(*snapshot.item) : input;
    std::optional<AffineTransform> step_pose;
    if (plan.filter_scope) step_pose = poses.steps[static_cast<std::size_t>(step)];
    for (; tap < taps && tap * plan.steps / taps == step; ++tap) {
      const auto& relative = poses.taps[static_cast<std::size_t>(tap)];
      AffineTransform placement{};
      if (!snapshot.item) {
        // The current picture under this tap, as Object motion draws it.
        if (relative) placement = *relative;
      } else if (plan.filter_scope) {
        // A canvas-space picture stands at its own pose: move it from there to the tap's.
        std::optional<AffineTransform> back;
        if (step_pose) back = inverse(*step_pose);
        if (relative && back) placement = compose(*relative, *back);
      } else if (relative) {
        placement = *relative;
      } else if (current_inverse) {
        placement = compose(*current_inverse, snapshot.world);
      }
      // An owner missing at this time adds no coverage; its taps keep the exposure normalized.
      const bool absent = snapshot.evaluated && !snapshot.item;
      effect.echo_samples.push_back({snapshot.item, placement,
          absent ? input : transformed_bounds(picture, placement), absent ? 0.0 : weight, 0.0});
    }
    if (snapshot.item) effect.motion_blur_snapshots.push_back({snapshot.item, picture});
  }
}

void append_deformation_copies(const DeformationPlan& plan, const DrawItem& current, Rect input,
                               const std::vector<DeformationSnapshot>& snapshots,
                               const DeformationPoses& poses) {
  auto& effect = *plan.effect;
  const auto current_inverse = inverse(current.world_matrix);
  std::vector<PlacedSnapshot> placed(snapshots.size());
  for (std::size_t index = 0; index < snapshots.size(); ++index) {
    const auto& snapshot = snapshots[index];
    auto& entry = placed[index];
    entry.item = snapshot.item;
    entry.absent = snapshot.evaluated && !snapshot.item;
    const auto& pose = poses.steps[index];
    if (!snapshot.item) {
      // The current picture: at the current frame, or moved there when over budget.
      if (pose) entry.placement = *pose;
    } else if (!plan.filter_scope) {
      if (pose) entry.placement = *pose;
      else if (current_inverse) entry.placement = compose(*current_inverse, snapshot.world);
    }
    // A canvas-space picture of an FX layer already stands at its own pose.
    const Rect picture = snapshot.item ? captured_picture_bounds(*snapshot.item) : input;
    entry.bounds = entry.absent ? input : transformed_bounds(picture, entry.placement);
    if (snapshot.item) effect.motion_blur_snapshots.push_back({snapshot.item, picture});
  }

  const double alignment = effect.motion_blur_alignment;
  const double strength = std::abs(alignment);
  // One copy of the stack: `travel` runs from 0 (nearest) to 1 (farthest). Its window is
  // averaged from the snapshots, each weighted by the part of the window its cell covers.
  const auto expose = [&](double travel, std::vector<EvaluatedEchoSample>& taps) {
    const double centre = alignment * plan.duration * travel;
    const double width = plan.duration * (1 - strength + strength * travel);
    const double low = centre - width / 2;
    const double high = centre + width / 2;
    std::vector<double> weights(placed.size());
    double total{};
    std::size_t nearest{};
    for (std::size_t index = 0; index < placed.size(); ++index) {
      const double cell = (plan.first_cell + static_cast<double>(index)) * plan.cell;
      weights[index] = std::max(0.0, std::min(high, cell + plan.cell / 2) - std::max(low, cell - plan.cell / 2));
      total += weights[index];
      const double nearest_cell = (plan.first_cell + static_cast<double>(nearest)) * plan.cell;
      if (std::abs(cell - centre) < std::abs(nearest_cell - centre)) nearest = index;
    }
    if (total <= 0) {
      // A window that touches no cell shows the snapshot nearest to it.
      weights[nearest] = 1;
      total = 1;
    }
    for (std::size_t index = 0; index < placed.size(); ++index) {
      if (weights[index] <= 0) continue;
      const auto& snapshot = placed[index];
      // An owner missing at that time adds no coverage to the copy.
      taps.push_back({snapshot.item, snapshot.placement, snapshot.bounds,
                      snapshot.absent ? 0.0 : weights[index] / total, 0.0});
    }
  };
  const auto nearer = static_cast<std::size_t>(effect.motion_blur_samples - 1);
  effect.motion_blur_layers.resize(nearer);
  expose(1.0, effect.echo_samples);
  for (std::size_t layer = 0; layer < nearer; ++layer) {
    if (strength == 1 && layer == 0) {
      // A zero-width window: the renderer draws the current input itself (FX-009).
      effect.motion_blur_layers[0].push_back({{}, {}, input, 1.0, 0.0});
      continue;
    }
    expose(static_cast<double>(layer) / static_cast<double>(nearer), effect.motion_blur_layers[layer]);
  }
}

}  // namespace vecto::core
