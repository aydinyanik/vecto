#include "lens_flare_canvas.hpp"

#include "vecto/application/lens_flare_spot_reports.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {
constexpr double kRingBase = 90.;

core::Point clamp_point(core::Point point) {
  return {std::clamp(point.x, -100000., 100000.), std::clamp(point.y, -100000., 100000.)};
}

// Where the line through `a` and `b` leaves `frame`, on both sides.
std::array<core::Point, 2> axis_across(core::Point a, core::Point b, core::Rect frame) {
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double length = std::hypot(dx, dy);
  if (length < 1e-9) return {a, a};
  const double reach = std::hypot(frame.width, frame.height) * 2;
  const core::Point direction{dx / length, dy / length};
  return {core::Point{a.x - direction.x * reach * .25, a.y - direction.y * reach * .25},
          core::Point{a.x + direction.x * reach, a.y + direction.y * reach}};
}

// The analysis cell a detected spot lies in, as an index into EvaluatedLensFlare::lights
// (cells in row order). Report positions include the Offset; the grid does not.
std::optional<std::size_t> spot_cell(const core::EvaluatedLensFlare& flare, const core::LensFlareSettings& settings,
                                     core::Point position) {
  const auto& grid = flare.spots->grid;
  if (grid.cell <= 0 || grid.columns <= 0 || grid.rows <= 0) return std::nullopt;
  const auto along = [&](double distance, std::int32_t count) {
    return std::clamp<std::int32_t>(std::int32_t(std::floor(distance / grid.cell)), 0, count - 1);
  };
  const auto column = along(position.x - settings.offset_x - grid.frame.x, grid.columns);
  const auto row = along(position.y - settings.offset_y - grid.frame.y, grid.rows);
  const auto cell = std::size_t(row) * std::size_t(grid.columns) + std::size_t(column);
  if (cell >= flare.lights.size()) return std::nullopt;
  return cell;
}

core::Point to_world(const core::EvaluatedLensFlare& flare, core::Point point) {
  return core::transform_point(flare.artboard_to_world, point);
}
} // namespace

std::optional<LensFlareGuideLight> lens_flare_guide_light(const core::EvaluatedLensFlare& flare,
    const core::LensFlareSettings& settings, std::optional<std::uint64_t> selected,
    const std::vector<LensFlareGuideSpot>& spots) {
  std::optional<LensFlareGuideLight> brightest;
  if (flare.spots) {
    float best = -1;
    for (const auto& spot : spots) {
      const auto cell = spot_cell(flare, settings, spot.position);
      if (!cell) continue;
      if (selected && flare.lights[*cell].identity == *selected) return LensFlareGuideLight{*cell, spot.position};
      if (spot.weight > best) {
        best = spot.weight;
        brightest = LensFlareGuideLight{*cell, spot.position};
      }
    }
    return brightest;
  }
  double best = -1;
  for (std::size_t i = 0; i < flare.lights.size(); ++i) {
    const auto& light = flare.lights[i];
    if (selected && light.identity == *selected) return LensFlareGuideLight{i, light.position};
    if (light.brightness > best) {
      best = light.brightness;
      brightest = LensFlareGuideLight{i, light.position};
    }
  }
  return brightest;
}

double lens_flare_ring_radius(const core::LensFlareSettings& settings) noexcept {
  return kRingBase * std::max(settings.size, .05);
}

namespace {
// The guide in the flare's artboard units.
LensFlareCanvasLayout artboard_layout(const core::EvaluatedLensFlare& flare, const core::LensFlareSettings& settings,
    std::optional<std::uint64_t> selected, const std::vector<LensFlareGuideSpot>& spots) {
  LensFlareCanvasLayout layout;
  layout.light = flare.light;
  layout.center = flare.center;
  layout.ring_radius = lens_flare_ring_radius(settings);
  layout.ring = {flare.light.x + layout.ring_radius, flare.light.y};
  const auto guide = lens_flare_guide_light(flare, settings, selected, spots);
  layout.axis = axis_across(guide ? guide->position : flare.light, flare.center, flare.frame);
  // Bright Spots with nothing detected have no light to follow (the instances sit at
  // every cell centre).
  if (flare.spots && !guide) return layout;
  // A spot's ghost moves by its `follow` times the spot's move from the cell centre.
  core::Point moved{};
  if (flare.spots) {
    const auto cell = flare.lights[guide->light].position;
    moved = {guide->position.x - cell.x, guide->position.y - cell.y};
  }
  // Axis elements (ghosts and Lens Orbs, rings, hoops, caustics, textures and Chroma
  // Fans short of the light) get a ghost marker; a ghost's own Texture (LF-7) shares its
  // ghost's.
  for (const auto& instance : flare.instances) {
    if (guide && instance.light != guide->light) continue;
    const bool short_of_light = instance.follow < 1.;
    if (instance.kind == core::LensFlareInstanceKind::ghost || instance.kind == core::LensFlareInstanceKind::ring ||
        instance.kind == core::LensFlareInstanceKind::caustic ||
        (instance.kind == core::LensFlareInstanceKind::texture && short_of_light && !instance.masked) ||
        (instance.kind == core::LensFlareInstanceKind::fan && short_of_light))
      layout.markers.emplace_back(instance.element, core::Point{instance.center.x + instance.follow * moved.x,
                                                                instance.center.y + instance.follow * moved.y});
  }
  return layout;
}
} // namespace

LensFlareCanvasLayout lens_flare_canvas_layout(const core::EvaluatedLensFlare& flare, const core::LensFlareSettings& settings,
    std::optional<std::uint64_t> selected, const std::vector<LensFlareGuideSpot>& spots) {
  auto layout = artboard_layout(flare, settings, selected, spots);
  layout.light = to_world(flare, layout.light);
  layout.ring = to_world(flare, layout.ring);
  layout.center = to_world(flare, layout.center);
  for (auto& point : layout.axis) point = to_world(flare, point);
  for (auto& marker : layout.markers) marker.second = to_world(flare, marker.second);
  return layout;
}

std::optional<std::uint64_t> lens_flare_light_at(const core::EvaluatedLensFlare& flare, const core::LensFlareSettings& settings,
    const std::vector<LensFlareGuideSpot>& spots, core::Point world, double tolerance) {
  const auto to_artboard = core::inverse(flare.artboard_to_world);
  if (!to_artboard) return std::nullopt;
  const auto point = core::transform_point(*to_artboard, world);
  std::optional<std::uint64_t> hit;
  double nearest = std::numeric_limits<double>::infinity();
  const auto consider = [&](const core::LensFlareLight& light, core::Point position) {
    const double distance = std::hypot(point.x - position.x, point.y - position.y);
    if (distance <= std::max(light.occlusion.radius, tolerance) && distance < nearest) {
      nearest = distance;
      hit = light.identity;
    }
  };
  if (flare.spots) {
    for (const auto& spot : spots)
      if (const auto cell = spot_cell(flare, settings, spot.position)) consider(flare.lights[*cell], spot.position);
    return hit;
  }
  for (const auto& light : flare.lights) consider(light, light.position);
  return hit;
}

std::vector<LensFlareGuideSpot> lens_flare_guide_spots(const core::Uuid& effect, const core::EvaluatedLensFlare& flare) {
  std::vector<LensFlareGuideSpot> spots;
  if (!flare.spots) return spots;
  const auto& reports = application::LensFlareSpotReports::instance();
  auto report = reports.find(effect, flare.spots->key);
  if (!report) report = reports.latest(effect);
  if (!report) return spots;
  for (const auto& spot : report->spots)
    if (spot.state == application::LensFlareSpotState::active) spots.push_back({spot.position, spot.weight});
  return spots;
}

std::optional<core::EffectProperties> lens_flare_handle_patch(TransformHandle handle, const core::EffectEntry& start,
    core::Point light, core::Point start_world, core::Point sample_world, bool shift, bool alt) {
  const auto& settings = start.lens_flare;
  const double dx = sample_world.x - start_world.x;
  const double dy = sample_world.y - start_world.y;
  core::EffectProperties properties;
  auto& patch = properties.lens_flare.emplace();
  if (handle == TransformHandle::effect_strength || (handle == TransformHandle::effect_offset && alt)) {
    const auto offset = clamp_point({settings.center_offset_x + dx, settings.center_offset_y + dy});
    patch.center_offset_x = offset.x;
    patch.center_offset_y = offset.y;
  } else if (handle == TransformHandle::effect_offset) {
    // Object mode moves the Offset from the Light Object; Bright Spots moves every
    // detected light by the Offset (LF-4b).
    if ((settings.source_mode == core::LensFlareSourceMode::object && start.lens_flare_light) ||
        settings.source_mode == core::LensFlareSourceMode::bright_spots) {
      const auto offset = clamp_point({settings.offset_x + dx, settings.offset_y + dy});
      patch.offset_x = offset.x;
      patch.offset_y = offset.y;
    } else {
      const auto position = clamp_point({settings.position_x + dx, settings.position_y + dy});
      patch.position_x = position.x;
      patch.position_y = position.y;
    }
  } else if (handle == TransformHandle::effect_radius) {
    const double from = std::hypot(start_world.x - light.x, start_world.y - light.y);
    const double to = std::hypot(sample_world.x - light.x, sample_world.y - light.y);
    if (from < 1e-6) return std::nullopt;
    const double ratio = to / from;
    if (shift) patch.intensity = std::clamp(settings.intensity * ratio, 0., 10.);
    else patch.size = std::clamp(settings.size * ratio, 0., 10.);
  } else {
    return std::nullopt;
  }
  return properties;
}

std::optional<core::Uuid> lens_flare_marker_at(const LensFlareCanvasLayout& layout, core::Point world, double tolerance) {
  std::optional<core::Uuid> best;
  double nearest = tolerance;
  for (const auto& [element, point] : layout.markers) {
    const double distance = std::hypot(point.x - world.x, point.y - world.y);
    if (distance <= nearest) {
      nearest = distance;
      best = element;
    }
  }
  return best;
}
} // namespace vecto::ui::windows
