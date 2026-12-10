#include "vecto/core/rig_binding_weights.hpp"

#include <algorithm>
#include <bit>
#include <unordered_set>

namespace vecto::core {
namespace {
// Lattices beyond this many nodes sample at a coarser cell.
constexpr std::int64_t kMaximumLatticeNodes = 1 << 20;

void mix(std::uint64_t& value, std::uint64_t part) noexcept {
  value ^= part;
  value *= 1099511628211ULL;
}

// Finest level and the union of tile bounds over a part's grids.
std::optional<std::pair<std::int32_t, Rect>> extent_of(const RigPartWeights& part) {
  std::optional<std::int32_t> finest;
  std::optional<Rect> bounds;
  for (const auto& grid : part.bones) {
    if (grid.empty()) continue;
    finest = std::min(finest.value_or(grid.levels().front()), grid.levels().front());
    const auto rect = *grid.bounds();
    if (!bounds) { bounds = rect; continue; }
    const double right = std::max(bounds->x + bounds->width, rect.x + rect.width);
    const double bottom = std::max(bounds->y + bounds->height, rect.y + rect.height);
    bounds->x = std::min(bounds->x, rect.x);
    bounds->y = std::min(bounds->y, rect.y);
    bounds->width = right - bounds->x;
    bounds->height = bottom - bounds->y;
  }
  if (!finest) return std::nullopt;
  return std::pair{*finest, *bounds};
}

std::shared_ptr<const RigWeightLattice> flatten(const RigPartWeights& part) {
  const auto extent = extent_of(part);
  if (!extent || part.bones.size() > 255) return {};
  auto lattice = std::make_shared<RigWeightLattice>();
  const auto& [level, bounds] = *extent;
  double cell = paint_field_cell_size(level);
  double columns{}, rows{};
  for (;;) {
    columns = std::ceil(bounds.width / cell) + 1.0;
    rows = std::ceil(bounds.height / cell) + 1.0;
    if (columns * rows <= static_cast<double>(kMaximumLatticeNodes)) break;
    cell *= 2.0;
  }
  lattice->origin = {bounds.x, bounds.y};
  lattice->cell = cell;
  lattice->columns = static_cast<std::int32_t>(columns);
  lattice->rows = static_cast<std::int32_t>(rows);
  lattice->nodes.resize(std::size_t(lattice->columns) * std::size_t(lattice->rows));
  std::vector<std::pair<double, std::uint8_t>> values(part.bones.size());
  for (std::int32_t j = 0; j < lattice->rows; ++j)
    for (std::int32_t i = 0; i < lattice->columns; ++i) {
      const Point at{bounds.x + i * cell, bounds.y + j * cell};
      for (std::size_t b = 0; b < part.bones.size(); ++b)
        values[b] = {part.bones[b].empty() ? 0.0 : sample_paint_field_grid(part.bones[b], at), std::uint8_t(b)};
      const auto keep = std::min<std::size_t>(4, values.size());
      std::partial_sort(values.begin(), values.begin() + std::ptrdiff_t(keep), values.end(),
                        [](const auto& a, const auto& b) { return a.first > b.first; });
      auto& node = lattice->nodes[std::size_t(j) * std::size_t(lattice->columns) + std::size_t(i)];
      for (std::size_t k = 0; k < keep; ++k) {
        node.bone[k] = values[k].second;
        node.weight[k] = float(values[k].first);
      }
    }
  return lattice;
}
}  // namespace

bool operator==(const RigBindingIntent& a, const RigBindingIntent& b) {
  const bool same_weights = a.weights == b.weights || (a.weights && b.weights && *a.weights == *b.weights);
  const bool same_cage = a.cage == b.cage || (a.cage && b.cage && *a.cage == *b.cage);
  return a.method == b.method && a.route == b.route && same_weights && same_cage && a.influence == b.influence &&
      a.start_width == b.start_width && a.end_width == b.end_width && a.delta_mush == b.delta_mush &&
      a.mush_amount == b.mush_amount && a.mush_radius == b.mush_radius && a.triangles == b.triangles &&
      a.expansion == b.expansion && a.refinement == b.refinement && a.engine == b.engine &&
      a.mesh_mode == b.mesh_mode && a.stiffness == b.stiffness;
}

bool valid_rig_binding(const RigBindingIntent& value) noexcept {
  if (value.route.size() > kMaximumRigBindingBones) return false;
  for (const auto& bone : value.route)
    if (!std::isfinite(bone.origin.x) || !std::isfinite(bone.origin.y) || !std::isfinite(bone.angle) ||
        !std::isfinite(bone.length) || bone.length <= 0 || !(bone.influence >= 0 && bone.influence <= 1) ||
        !std::isfinite(bone.across.x) || !std::isfinite(bone.across.y)) return false;
  for (const double n : {value.influence, value.start_width, value.end_width, value.mush_amount, value.mush_radius,
                         value.expansion, value.stiffness})
    if (!std::isfinite(n)) return false;
  if (value.triangles < kMinimumPuppetTriangles || value.triangles > kMaximumPuppetTriangles || value.refinement < 1 ||
      value.refinement > kMaximumPuppetRefinement || value.expansion < 0 || value.expansion > kMaximumPuppetExpansion ||
      value.engine > PuppetEngine::flexible || value.mesh_mode > PuppetMeshMode::per_object)
    return false;
  if (value.weights && !valid_rig_binding_weights(*value.weights, value.route.size())) return false;
  if (value.cage && !valid_rig_binding_cage(*value.cage)) return false;
  return value.influence >= 0 && value.influence <= 1 && value.start_width >= 0 && value.start_width <= 10 &&
      value.end_width >= 0 && value.end_width <= 10 && value.mush_amount >= 0 && value.mush_amount <= 1 &&
      value.mush_radius >= kMinimumRigMushRadius && value.mush_radius <= kMaximumRigMushRadius;
}

bool valid_rig_binding_weights(const RigBindingWeights& weights, std::size_t bones) noexcept {
  std::unordered_set<std::string_view> parts;
  for (const auto& part : weights.parts)
    if (part.part.text().empty() || !parts.insert(part.part.text()).second || part.bones.size() != bones) return false;
  return true;
}

const RigPartWeights* RigBindingWeights::part(const Uuid& id) const noexcept {
  const auto found = std::ranges::find(parts, id, &RigPartWeights::part);
  return found == parts.end() ? nullptr : &*found;
}

const RigWeightLattice* RigBindingWeights::lattice(const RigPartWeights& value) const noexcept {
  const auto index = std::size_t(&value - parts.data());
  return index < lattices.size() ? lattices[index].get() : nullptr;
}

double sample_rig_mush_mask(const RigPartWeights& part, Point rest) noexcept {
  return part.mush.empty() ? 1.0 : std::clamp(sample_paint_field_grid(part.mush, rest), 0.0, 1.0);
}

const RigCagePart* RigBindingCage::part(const Uuid& id) const noexcept {
  const auto found = std::ranges::find(parts, id, &RigCagePart::part);
  return found == parts.end() ? nullptr : &*found;
}

bool valid_rig_binding_cage(const RigBindingCage& cage) noexcept {
  std::unordered_set<std::string_view> parts;
  for (const auto& part : cage.parts)
    if (part.part.text().empty() || !parts.insert(part.part.text()).second) return false;
  return true;
}

namespace {
void mix_grid(std::uint64_t& fingerprint, const PaintFieldGrid& grid) {
  mix(fingerprint, grid.size());
  for (const auto& [key, node] : grid.sorted()) {
    mix(fingerprint, std::uint32_t(key.level));
    mix(fingerprint, std::uint32_t(key.x));
    mix(fingerprint, std::uint32_t(key.y));
    if (!node->samples) { mix(fingerprint, node->uniform); continue; }
    for (const auto value : *node->samples) mix(fingerprint, value);
  }
}

// Every grid of a part, mask and coverage last.
std::vector<const PaintFieldGrid*> grids_of(const RigPartWeights& part) {
  std::vector<const PaintFieldGrid*> grids;
  for (const auto& grid : part.bones) grids.push_back(&grid);
  grids.push_back(&part.mush);
  grids.push_back(&part.coverage);
  return grids;
}

// Fingerprints the parts and flattens each lattice that `reuse` does not supply.
std::shared_ptr<const RigBindingWeights> finish(std::vector<RigPartWeights> parts,
                                                const std::vector<std::shared_ptr<const RigWeightLattice>>& reuse) {
  auto result = std::make_shared<RigBindingWeights>();
  result->parts = std::move(parts);
  std::uint64_t fingerprint = 1469598103934665603ULL;
  for (std::size_t index = 0; index < result->parts.size(); ++index) {
    const auto& part = result->parts[index];
    for (const char c : part.part.text()) mix(fingerprint, std::uint8_t(c));
    for (const auto* grid : grids_of(part)) mix_grid(fingerprint, *grid);
    result->lattices.push_back(index < reuse.size() && reuse[index] ? reuse[index] : flatten(part));
  }
  result->fingerprint = fingerprint;
  return result;
}
}  // namespace

std::shared_ptr<const RigBindingWeights> make_rig_binding_weights(std::vector<RigPartWeights> parts) {
  return finish(std::move(parts), {});
}

std::shared_ptr<const RigBindingCage> make_rig_binding_cage(std::vector<RigCagePart> parts) {
  auto result = std::make_shared<RigBindingCage>();
  result->parts = std::move(parts);
  std::uint64_t fingerprint = 1099511628211ULL;
  for (const auto& part : result->parts) {
    for (const char c : part.part.text()) mix(fingerprint, std::uint8_t(c));
    mix_grid(fingerprint, part.coverage);
  }
  result->fingerprint = fingerprint;
  return result;
}

std::shared_ptr<const RigBindingWeights> replace_rig_part_weights(const RigBindingWeights& weights, RigPartWeights part) {
  auto parts = weights.parts;
  auto lattices = weights.lattices;
  lattices.resize(parts.size());
  const auto found = std::ranges::find(parts, part.part, &RigPartWeights::part);
  const auto index = std::size_t(found - parts.begin());
  if (found == parts.end()) parts.push_back(std::move(part));
  else *found = std::move(part);
  lattices.resize(parts.size());
  lattices[index] = nullptr;
  return finish(std::move(parts), lattices);
}

std::shared_ptr<const RigBindingWeights> rename_rig_weight_parts(const RigBindingWeights& weights,
                                                                 const std::vector<Uuid>& parts) {
  auto result = std::make_shared<RigBindingWeights>(weights);
  // The paint is unchanged: the fingerprint only has to follow the new ids.
  for (std::size_t i = 0; i < result->parts.size() && i < parts.size(); ++i) {
    result->parts[i].part = parts[i];
    for (const char c : parts[i].text()) mix(result->fingerprint, std::uint8_t(c));
  }
  return result;
}

bool sample_rig_part_weights(const RigBindingWeights& weights, const RigPartWeights& part, Point rest,
                             std::span<double> out) noexcept {
  std::ranges::fill(out, 0.0);
  if (const auto* lattice = weights.lattice(part)) {
    const double u = (rest.x - lattice->origin.x) / lattice->cell, v = (rest.y - lattice->origin.y) / lattice->cell;
    if (!(u >= 0 && v >= 0 && u <= lattice->columns - 1 && v <= lattice->rows - 1)) return false;
    const auto i = std::min(std::int32_t(u), std::max(lattice->columns - 2, 0));
    const auto j = std::min(std::int32_t(v), std::max(lattice->rows - 2, 0));
    const double fx = u - i, fy = v - j;
    const auto add = [&](std::int32_t x, std::int32_t y, double f) {
      if (f <= 0 || x >= lattice->columns || y >= lattice->rows) return;
      const auto& node = lattice->nodes[std::size_t(y) * std::size_t(lattice->columns) + std::size_t(x)];
      for (std::size_t k = 0; k < 4; ++k)
        if (node.weight[k] > 0 && node.bone[k] < out.size()) out[node.bone[k]] += f * node.weight[k];
    };
    add(i, j, (1 - fx) * (1 - fy));
    add(i + 1, j, fx * (1 - fy));
    add(i, j + 1, (1 - fx) * fy);
    add(i + 1, j + 1, fx * fy);
  } else {
    for (std::size_t b = 0; b < part.bones.size() && b < out.size(); ++b)
      out[b] = part.bones[b].empty() ? 0.0 : sample_paint_field_grid(part.bones[b], rest);
  }
  double total = 0;
  for (const double w : out) total += w;
  if (!(total > 1e-9)) { std::ranges::fill(out, 0.0); return false; }
  if (total > 1)
    for (auto& w : out) w /= total;
  return true;
}
}  // namespace vecto::core
