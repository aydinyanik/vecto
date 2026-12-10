#include "lens_flare_batches.hpp"
#include "lens_flare_kinds_shader.hpp"
#include "skia_working_color.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace vecto::renderer::detail {
core::Rect lens_flare_instance_bounds(const core::LensFlareInstance& instance, double px) {
  double x = 0;
  double y = 0;
  switch (instance.kind) {
    case core::LensFlareInstanceKind::disc:
      x = y = instance.radius * 3 + 2 * px;
      break;
    case core::LensFlareInstanceKind::glow:
      y = std::max(instance.extent, instance.radius * 4) + px;
      x = y * instance.aspect;
      // A turned ellipse (LF-7 Angle) stays inside the circle of its long radius.
      if (instance.angle != 0) x = y = std::max(x, y);
      break;
    case core::LensFlareInstanceKind::streak: {
      // LF-7: the glow's width and the Chromatic Split widen it
      // across; Asymmetry lengthens one side.
      const double across = 6 * std::max(instance.extent * instance.glow_width, 2 * px) + 3 * px +
          instance.split + instance.break_spread;
      const double along = instance.radius * (1 + std::abs(instance.asymmetry));
      const double c = std::abs(std::cos(instance.angle));
      const double s = std::abs(std::sin(instance.angle));
      x = along * c + across * s;
      y = along * s + across * c;
      break;
    }
    case core::LensFlareInstanceKind::ghost:
      y = core::lens_flare_ghost_shape_reach(instance) * instance.radius *
              (1 + .5 * std::min(instance.chroma, .6) + .12 * instance.wobble + instance.softness) +
          3 * px;
      x = y * instance.aspect;
      break;
    case core::LensFlareInstanceKind::dirt:
      return {};
    case core::LensFlareInstanceKind::ring: {
      const double soft = std::max(instance.extent, px) * (1 + 8 * instance.softness);
      y = instance.radius * (1 + .08 * instance.chroma) + 8 * soft + 3 * px + (instance.streaks > 0 ? instance.streak_length : 0);
      x = y * instance.aspect;
      break;
    }
    case core::LensFlareInstanceKind::star:
      y = std::max(instance.radius, 3 * instance.halo) + 3 * px;
      x = y * instance.aspect;
      break;
    case core::LensFlareInstanceKind::caustic:
      y = instance.radius * (1 + .06 * instance.chroma + .4 * instance.softness) +
          12 * std::max(instance.extent, px) + 3 * px;
      x = y * instance.aspect;
      break;
    case core::LensFlareInstanceKind::fan:
      x = y = instance.radius + 3 * px;
      break;
    case core::LensFlareInstanceKind::texture:
    case core::LensFlareInstanceKind::moon:
    case core::LensFlareInstanceKind::image_ghost:
      return {};
  }
  return {instance.center.x - x, instance.center.y - y, 2 * x, 2 * y};
}

core::Rect lens_flare_unite(const core::Rect& a, const core::Rect& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const double left = std::min(a.x, b.x);
  const double top = std::min(a.y, b.y);
  return {left, top, std::max(a.x + a.width, b.x + b.width) - left, std::max(a.y + a.height, b.y + b.height) - top};
}

core::Rect lens_flare_intersect(const core::Rect& a, const core::Rect& b) {
  const double left = std::max(a.x, b.x);
  const double top = std::max(a.y, b.y);
  const double right = std::min(a.x + a.width, b.x + b.width);
  const double bottom = std::min(a.y + a.height, b.y + b.height);
  return right > left && bottom > top ? core::Rect{left, top, right - left, bottom - top} : core::Rect{};
}

namespace {
// Population instances in batches of nearby instances of similar size, so a batch's
// rect stays small and each pixel loops over the instances that can reach it: by size
// class first, then along a Morton curve over the frame. The order is a pure function
// of the instances, so a still population draws the same batches every frame.
std::vector<std::size_t> spatial_order(const std::vector<core::LensFlareInstance>& instances, double units_per_pixel,
                                       const core::Rect& frame) {
  const auto spread = [](std::uint32_t v) {
    v &= 0xFFFFu;
    v = (v | (v << 8)) & 0x00FF00FFu;
    v = (v | (v << 4)) & 0x0F0F0F0Fu;
    v = (v | (v << 2)) & 0x33333333u;
    return (v | (v << 1)) & 0x55555555u;
  };
  const double span = std::max({frame.width, frame.height, 1e-6});
  std::vector<std::pair<std::uint64_t, std::size_t>> keyed;
  keyed.reserve(instances.size());
  for (std::size_t i = 0; i < instances.size(); ++i) {
    const auto& instance = instances[i];
    if (instance.kind == core::LensFlareInstanceKind::dirt) continue;
    const auto bounds = lens_flare_instance_bounds(instance, units_per_pixel);
    const double extent = std::max({bounds.width, bounds.height, span / 512.});
    const auto size_class = std::uint64_t(std::clamp(std::ceil(std::log2(extent * 64. / span)), 0., 15.));
    const auto cell = [&](double value, double origin) {
      return std::uint32_t(std::clamp((value - origin) / span * 256., 0., 255.));
    };
    const auto morton = spread(cell(bounds.x + bounds.width * .5, frame.x)) |
        (spread(cell(bounds.y + bounds.height * .5, frame.y)) << 1);
    keyed.emplace_back((size_class << 32) | morton, i);
  }
  std::ranges::stable_sort(keyed, {}, &std::pair<std::uint64_t, std::size_t>::first);
  std::vector<std::size_t> order;
  order.reserve(keyed.size());
  for (const auto& entry : keyed) order.push_back(entry.second);
  return order;
}

// Packs one instance into `slot` of `batch` and returns the area it lights. `reach`
// widens the area by how far an occluded glow may move (0 without occluders; a
// population light moves by its own disc radius).
core::Rect pack_instance(Batch& batch, std::size_t slot, const core::LensFlareInstance& instance, double units_per_pixel,
                         double reach, const PopulationPack* population) {
  const auto color = working_color(instance.color);
  const float energy = float(instance.energy) * color.fA;
  const float kind = float(static_cast<int>(instance.kind));
  batch.geo[slot] = {float(instance.center.x), float(instance.center.y), float(instance.radius), float(instance.extent)};
  switch (instance.kind) {
    case core::LensFlareInstanceKind::glow:
      batch.form[slot] = {float(instance.halo), float(std::max(instance.aspect, 1e-3)), float(instance.shape), 0};
      break;
    case core::LensFlareInstanceKind::streak:
      batch.form[slot] = {float(instance.shape), 1, float(instance.angle), float(std::min(instance.chroma, .9))};
      break;
    default:
      batch.form[slot] = {float(instance.shape), float(std::max(instance.aspect, 1e-3)), float(instance.angle),
                          float(std::min(instance.chroma, .6))};
      break;
  }
  batch.ring[slot] = {float(instance.edge), float(instance.fill), float(instance.softness), float(instance.blades)};
  batch.tint[slot] = {color.fR * energy, color.fG * energy, color.fB * energy, kind};
  const auto far = working_color(instance.far_color);
  const float far_energy = float(instance.energy) * far.fA;
  batch.axis[slot] = {float(instance.axis.x), float(instance.axis.y), float(instance.clip), float(instance.clip_softness)};
  batch.tint2[slot] = {far.fR * far_energy, far.fG * far_energy, far.fB * far_energy, float(instance.side)};
  batch.extra[slot] = {float(instance.core), float(instance.dirt), float(instance.phase), float(instance.wobble)};
  pack_lens_flare_kind(instance, batch.form[slot], batch.ring[slot], batch.axis[slot], batch.extra[slot]);
  pack_lens_flare_features(instance, slot, batch.geo[slot], batch.form[slot], batch.ring[slot], batch.axis[slot],
                           batch.extra[slot], batch.features);
  batch.extended = batch.extended || instance.kind >= core::LensFlareInstanceKind::ring;
  if (core::lens_flare_instance_featured(instance)) batch.featured = batch.extended = true;
  const bool moves = instance.kind == core::LensFlareInstanceKind::glow || instance.kind == core::LensFlareInstanceKind::disc ||
      instance.kind == core::LensFlareInstanceKind::star;
  batch.occlusion[slot] = {float(instance.occlusion_response), moves ? 1.f : 0.f, 0, 0};
  double moved = reach;
  if (population && instance.light < population->colors.size()) {
    const auto& light = population->colors[instance.light];
    for (auto* value : {&batch.tint[slot], &batch.tint2[slot]}) {
      value->x *= light.fR;
      value->y *= light.fG;
      value->z *= light.fB;
    }
    const float radius = population->radii[instance.light];
    batch.occlusion[slot].z = float(instance.light);
    batch.occlusion[slot].w = radius;
    if (reach > 0) moved = radius;
  }
  auto area = lens_flare_instance_bounds(instance, units_per_pixel);
  if (population && population->spots) {
    // A spot moves the instance by follow x its offset and scales it about its centre.
    const float radius = instance.light < population->radii.size() ? population->radii[instance.light] : 0.f;
    batch.spot[slot] = {float(instance.light), float(instance.follow), radius, 0};
    const double grow = .5 * (population->scale - 1.);
    const double travel = std::abs(instance.follow) * population->reach;
    const double occluded = reach > 0 && moves ? radius * population->scale : 0.;
    const double x = area.width * grow + travel + occluded;
    const double y = area.height * grow + travel + occluded;
    return {area.x - x, area.y - y, area.width + 2 * x, area.height + 2 * y};
  }
  if (moved > 0 && moves) area = {area.x - moved, area.y - moved, area.width + 2 * moved, area.height + 2 * moved};
  return area;
}

} // namespace

// The instances 48 per batch, each batch over its instances' union; the first batch
// replaces (it composites the input), the rest add. One light keeps the instances'
// order; population lights (LF-4a) go in spatial order (spatial_order) so each batch
// stays local. (Cutting the frame into tiles was measured slower: the extra draws
// cost more than the per-pixel loop they save, since flare instances are large.)
std::vector<Batch> pack_batches(const std::vector<core::LensFlareInstance>& instances, double units_per_pixel,
                                const core::Rect& frame, double reach, const PopulationPack* population) {
  std::vector<std::size_t> order;
  if (population) {
    order = spatial_order(instances, units_per_pixel, frame);
  } else {
    order.resize(instances.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  }
  std::vector<Batch> batches;
  for (const auto index : order) {
    const auto& instance = instances[index];
    // Lens Dirt is a pass term; Textured and Moon elements draw in their own pass (LF-5).
    if (instance.kind == core::LensFlareInstanceKind::dirt || instance.kind == core::LensFlareInstanceKind::texture ||
        instance.kind == core::LensFlareInstanceKind::moon ||
        instance.kind == core::LensFlareInstanceKind::image_ghost)
      continue;
    if (batches.empty() || batches.back().count == kLensFlareBatch) batches.emplace_back();
    auto& batch = batches.back();
    const auto slot = std::size_t(batch.count++);
    batch.area = lens_flare_unite(batch.area, pack_instance(batch, slot, instance, units_per_pixel, reach, population));

  }
  for (auto& batch : batches) {
    batch.reach = batch.area;
    batch.area = lens_flare_intersect(batch.area, frame);
  }
  if (!batches.empty()) batches.front().first = true;
  return batches;
}

SkRect lens_flare_sk_rect(const core::Rect& rect) {
  return SkRect::MakeXYWH(float(rect.x), float(rect.y), float(rect.width), float(rect.height));
}
} // namespace vecto::renderer::detail
