#include "vecto/core/document.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

struct LocatedFill final {
  AppearanceTarget target;
  AppearanceEntry* entry{};
};

bool append_unique(std::vector<Uuid>& values, const Uuid& value) {
  if (std::ranges::find(values, value) != values.end()) return false;
  values.push_back(value);
  return true;
}

std::vector<LocatedFill> locate_fills(
    Document& document, const std::vector<AppearanceEntrySelection>& selections) {
  std::vector<LocatedFill> result;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    const auto owners=selection.target.kind==AppearanceOwnerKind::base ?
        std::vector<Uuid>{selection.target.id} : document.appearance.style_owners(selection.target.id);
    if(std::ranges::any_of(owners,[&](const Uuid& owner) {
      return document.effective_lock(owner,LockScope::hierarchy) || document.effective_lock(owner,LockScope::full_branch);
    })) return {};
    auto* entries = document.appearance.mutable_appearance_entries(selection.target);
    if (!entries) return {};
    const auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
    if (found == entries->end() || found->kind != AppearanceEntryKind::fill) return {};
    const std::string key = std::to_string(static_cast<unsigned>(selection.target.kind)) +
        '|' + selection.target.id.text() + '|' + selection.entry.text();
    if (unique.insert(key).second) result.push_back({selection.target, &*found});
  }
  return result;
}

void changed_owners(Document& document, const std::vector<LocatedFill>& fills,
                    std::vector<Uuid>& changed) {
  for (const auto& located : fills) {
    if (located.target.kind != AppearanceOwnerKind::style_definition) {
      append_unique(changed, located.target.id);
    } else {
      for (const auto& owner : document.appearance.style_owners(located.target.id))
        append_unique(changed, owner);
    }
  }
}

std::pair<Color, Color> solid_gradient_colors(Color color) noexcept {
  color = color_in_space(color, ColorSpace::srgb);
  auto light = color, dark = color;
  if (color.red == color.green && color.green == color.blue) {
    light.red = light.green = light.blue = 1.0;
    dark.red = dark.green = dark.blue = 0.0;
  } else {
    auto ramp = [](double v, bool lighter) {
      const double overlay = v <= .5 ? (lighter ? 2 * v : 0) : (lighter ? 1 : 2 * v - 1);
      return (v + overlay) * .5;
    };
    light.red = ramp(color.red, true); light.green = ramp(color.green, true); light.blue = ramp(color.blue, true);
    dark.red = ramp(color.red, false); dark.green = ramp(color.green, false); dark.blue = ramp(color.blue, false);
    if (light == dark) {
      light.red += (1 - light.red) * .25; light.green += (1 - light.green) * .25; light.blue += (1 - light.blue) * .25;
      dark.red *= .75; dark.green *= .75; dark.blue *= .75;
    }
  }
  return {light, dark};
}

void make_default_ramp(AppearanceEntry& entry) {
  entry.material.stops = default_gradient_stops(entry.color);
}

bool noise_type(FillMaterialType type) noexcept {
  return type == FillMaterialType::noise || type == FillMaterialType::perlin_fbm ||
      type == FillMaterialType::worley;
}

AffineTransform centered_mapping(FillMaterialType type) noexcept {
  if (type == FillMaterialType::radial_gradient ||
      type == FillMaterialType::conic_gradient ||
      type == FillMaterialType::diamond_gradient)
    return {2.0, 0.0, 0.0, 2.0, -1.0, -1.0};
  if (noise_type(type))
    return {1.0, 0.0, 0.0, 1.0, -0.5, -0.5};
  // Linear keeps t spanning 0..1 while its visible axis crosses the center.
  return {1.0, 0.0, 0.0, 1.0, 0.0, -0.5};
}

}  // namespace

std::vector<GradientStop> default_gradient_stops(Color color) {
  const auto [first, last] = solid_gradient_colors(color);
  return {{make_uuid_v7(), 0.0, first}, {make_uuid_v7(), 1.0, last}};
}

#include "gradient_value_document.inc"
#include "freeform_gradient_document.inc"

bool AppearanceFamily::set_fill_material_type(
    const std::vector<AppearanceEntrySelection>& selections,
    FillMaterialType type) {
  if (selections.empty() || type == FillMaterialType::unknown) return false;
  auto fills = locate_fills(doc(), selections);
  if (fills.size() != selections.size()) return false;
  bool changed_any = false;
  for (auto& located : fills) {
    if (located.entry->material.type == type) continue;
    const auto previous = located.entry->material;
    auto material = previous.type == FillMaterialType::unknown ? FillMaterialIntent{} : previous;
    material.type = type;
    material.type_discriminator = std::string(fill_material_type_name(type));
    material.mapping_space = previous.mapping_space;
    if (type == FillMaterialType::freeform_gradient) material.mapping_space = MappingSpace::object_bounds;
    // Coordinate gradients share one authored start/end axis. Keep that axis
    // dormant while SDF is selected (SDF never samples it), so changing the
    // gradient family does not make the user's canvas handles jump.
    const bool create_ramp = material.stops.empty();
    material.mapping_transform = create_ramp
        ? centered_mapping(type == FillMaterialType::sdf_gradient || type == FillMaterialType::curvature ||
                                   type == FillMaterialType::thickness
                               ? FillMaterialType::linear_gradient
                               : type)
        : previous.mapping_transform;
    if (type == FillMaterialType::freeform_gradient) {
      material.mapping_transform = {};
      if (material.freeform_points.empty())
        for (const Point uv : {Point{0.0, 0.0}, Point{1.0, 0.0}, Point{1.0, 1.0}, Point{0.0, 1.0}})
          material.freeform_points.push_back({make_uuid_v7(), uv, located.entry->color, 1.0});
    }
    // Family is keyable. Keep the shared ramp, IDs and dormant parameters even
    // in Solid so a type track can activate them without baking sampled state.
    // A new Pattern fill starts on the document's first Pattern; the user can repoint it.
    if (type == FillMaterialType::pattern && !material.pattern_source)
      for (const auto& group : doc().groups())
        if (group.pattern) { material.pattern_source = group.id; break; }
    located.entry->material = std::move(material);
    if (type != FillMaterialType::solid && create_ramp) make_default_ramp(*located.entry);
    changed_any = true;
  }
  if (!changed_any) return true;
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

Uuid AppearanceFamily::add_gradient_stop(const AppearanceEntrySelection& selection,
                                         double offset, Color color) {
  if (!is_finite(offset) || offset < 0.0 || offset > 1.0) return {};
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U || fills.front().entry->material.type == FillMaterialType::solid ||
      fills.front().entry->material.type == FillMaterialType::unknown) return {};
  GradientStop stop{make_uuid_v7(), offset, color};
  stop.interpolation = inserted_stop_interpolation(fills.front().entry->material.stops, offset);
  fills.front().entry->material.sampling.reset();
  fills.front().entry->material.stops.push_back(stop);
  std::stable_sort(fills.front().entry->material.stops.begin(),
                   fills.front().entry->material.stops.end(),
                   [](const GradientStop& left, const GradientStop& right) {
    if (left.offset != right.offset) return left.offset < right.offset;
    return left.id.text() < right.id.text();
  });
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return stop.id;
}

bool AppearanceFamily::delete_gradient_stop(const AppearanceEntrySelection& selection,
                                            const Uuid& stop) noexcept {
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U) return false;
  auto& material = fills.front().entry->material;
  auto& stops = material.stops;
  const auto size = stops.size();
  std::erase_if(stops, [&](const GradientStop& value) { return value.id == stop; });
  if (stops.size() == size) return false;
  material.sampling.reset();
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::move_gradient_stop(const AppearanceEntrySelection& selection,
                                          const Uuid& stop, double offset) noexcept {
  if (!is_finite(offset) || offset < 0.0 || offset > 1.0) return false;
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U) return false;
  auto& stops = fills.front().entry->material.stops;
  const auto found = std::ranges::find(stops, stop, &GradientStop::id);
  if (found == stops.end() || found->offset == offset) return false;
  found->offset = offset;
  fills.front().entry->material.sampling.reset();
  std::stable_sort(stops.begin(), stops.end(),
                   [](const GradientStop& left, const GradientStop& right) {
    if (left.offset != right.offset) return left.offset < right.offset;
    return left.id.text() < right.id.text();
  });
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_gradient_stop_color(
    const AppearanceEntrySelection& selection, const Uuid& stop,
    Color color) noexcept {
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U) return false;
  auto& stops = fills.front().entry->material.stops;
  const auto found = std::ranges::find(stops, stop, &GradientStop::id);
  if (found == stops.end() || found->color == color) return false;
  found->color = color;
  fills.front().entry->material.sampling.reset();
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::arrange_gradient_stops(
    const AppearanceEntrySelection& selection,
    GradientStopArrangement arrangement) {
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U) return false;
  auto& material = fills.front().entry->material;
  auto& stops = material.stops;
  if (stops.size() < 2U || material.type == FillMaterialType::solid ||
      material.type == FillMaterialType::unknown) return false;
  const auto before = stops;
  if (arrangement == GradientStopArrangement::even) {
    const double denominator = static_cast<double>(stops.size() - 1U);
    for (std::size_t index = 0; index < stops.size(); ++index)
      stops[index].offset = static_cast<double>(index) / denominator;
  } else if (arrangement == GradientStopArrangement::reverse) {
    reverse_gradient_stops(stops);
  } else {
    if (stops.size() * 2U > 256U) return false;
    const auto source = stops;
    stops.clear(); stops.reserve(source.size() * 2U);
    for (auto stop : source) { stop.offset *= 0.5; stops.push_back(std::move(stop)); }
    std::unordered_map<std::string, Uuid> copied_ids;
    for (auto stop : source) {
      const auto id = make_uuid_v7(); copied_ids.emplace(stop.id.text(), id);
      stop.id = id; stop.offset = 0.5 + stop.offset * 0.5;
      stops.push_back(std::move(stop));
    }
    doc().clone_appearance_animation(selection.target.id, selection.target.id, copied_ids, true);
  }
  if (stops == before) return false;
  material.sampling.reset();
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_sampled_gradient(
    const AppearanceEntrySelection& selection,
    const std::vector<GradientSample>& samples, std::size_t color_count) {
  auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U || samples.size() < 2U || samples.size() > 1024U ||
      color_count < 2U || color_count > std::min<std::size_t>(256U, samples.size()) ||
      !std::ranges::is_sorted(samples, {}, &GradientSample::offset) ||
      !std::ranges::all_of(samples, [](const GradientSample& sample) {
        return is_finite(sample.offset) && sample.offset >= 0.0 && sample.offset <= 1.0;
      })) return false;
  auto& material = fills.front().entry->material;
  if (material.type == FillMaterialType::solid ||
      material.type == FillMaterialType::unknown) return false;
  const auto reduced = reduce_gradient_samples(samples, color_count);
  std::vector<GradientStop> value;
  for (const auto& sample : reduced) value.push_back({{}, sample.offset, sample.color});
  SampledGradientIntent sampling{samples, static_cast<std::uint16_t>(color_count)};
  if (!set_gradient_value({selection}, value, false)) return false;
  material.sampling = std::move(sampling);
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_material_properties(
    const std::vector<AppearanceEntrySelection>& selections,
    const MaterialProperties& properties) noexcept {
  if(properties.path_mode || properties.path_reverse || properties.path_enabled) return false; // Stroke-only patch
  const bool sdf_transform = properties.sdf_offset || properties.sdf_rotation ||
      properties.sdf_scale || properties.sdf_pivot || properties.sdf_pivot_offset ||
      properties.sdf_scale_mode || properties.sdf_offset_x || properties.sdf_offset_y ||
      properties.sdf_scale_x || properties.sdf_scale_y || properties.sdf_pivot_offset_x || properties.sdf_pivot_offset_y;
  if (selections.empty() || (!properties.mapping_transform && !properties.extend &&
      !properties.seed && !properties.scale && !properties.octaves &&
      !properties.lacunarity && !properties.gain && !properties.noise && !properties.noise_settings &&
      !properties.distance && !sdf_transform && !material_animation_patch_present(properties))) return false;
  if ((properties.mapping_space && *properties.mapping_space!=MappingSpace::object_bounds && *properties.mapping_space!=MappingSpace::world) ||
      (properties.noise && properties.noise_settings) || (properties.mapping_transform && !valid_fill_material(FillMaterialIntent{
          .mapping_transform = *properties.mapping_transform})) ||
      (properties.extend && *properties.extend != GradientExtendMode::pad &&
       *properties.extend != GradientExtendMode::repeat &&
       *properties.extend != GradientExtendMode::reflect) ||
      (properties.interpolation && blend_color_space_name(*properties.interpolation).empty()) ||
      (properties.scale && (!is_finite(*properties.scale) || *properties.scale <= 0.0)) ||
      (properties.octaves && (*properties.octaves < 1U || *properties.octaves > 8U)) ||
      (properties.lacunarity && (!is_finite(*properties.lacunarity) ||
                                 *properties.lacunarity <= 0.0)) ||
      (properties.gain && (!is_finite(*properties.gain) ||
                           *properties.gain < 0.0 || *properties.gain > 1.0)) ||
      (properties.noise && !valid_scalar_noise_settings(*properties.noise)) ||
      (properties.distance && (!is_finite(*properties.distance) ||
                               *properties.distance <= 0.0)) ||
      (properties.sdf_offset && (!is_finite(properties.sdf_offset->x) ||
                                 !is_finite(properties.sdf_offset->y))) ||
      (properties.sdf_rotation && !is_finite(*properties.sdf_rotation)) ||
      (properties.sdf_scale && (!is_finite(properties.sdf_scale->x) ||
          !is_finite(properties.sdf_scale->y) || properties.sdf_scale->x <= 0.0 ||
          properties.sdf_scale->y <= 0.0)) ||
      (properties.sdf_pivot && *properties.sdf_pivot != SdfPivotMode::source_center &&
                               *properties.sdf_pivot != SdfPivotMode::fill_center) ||
      (properties.sdf_pivot_offset &&
          (!is_finite(properties.sdf_pivot_offset->x) ||
           !is_finite(properties.sdf_pivot_offset->y))) ||
      (properties.sdf_scale_mode &&
          *properties.sdf_scale_mode != SdfScaleMode::euclidean &&
          *properties.sdf_scale_mode != SdfScaleMode::anisotropic)) return false;
  auto fills = locate_fills(doc(), selections);
  if (fills.size() != selections.size()) return false;
  for (const auto& located : fills) {
    const auto type = located.entry->material.type;
    auto checked=located.entry->material;
    if(!apply_material_animation_patch(checked,properties)) return false;
    if ((properties.seed || properties.scale) && !noise_type(type)) return false;
    if ((properties.octaves || properties.lacunarity || properties.gain) &&
        type != FillMaterialType::perlin_fbm) return false;
    if(properties.noise_settings) {
      auto noise=material_noise_settings(located.entry->material);
      properties.noise_settings->apply(noise);
      if(!valid_scalar_noise_settings(noise)) return false;
    }
    if (type == FillMaterialType::unknown) return false;
  }
  bool changed_any = false;
  for (auto& located : fills) {
    const auto before = located.entry->material;
    if (properties.seed) located.entry->material.seed = *properties.seed;
    if (properties.scale) located.entry->material.scale = *properties.scale;
    if (properties.octaves) located.entry->material.octaves = *properties.octaves;
    if (properties.lacunarity) located.entry->material.lacunarity = *properties.lacunarity;
    if (properties.gain) located.entry->material.gain = *properties.gain;
    if (properties.noise || properties.noise_settings) {
      auto noise=properties.noise ? *properties.noise : material_noise_settings(located.entry->material);
      if(properties.noise_settings) properties.noise_settings->apply(noise);
      // Editing either legacy noise kind upgrades it to the canonical unified
      // material without disturbing mapping, ramp, or stable stop IDs.
      if (located.entry->material.type == FillMaterialType::perlin_fbm ||
          located.entry->material.type == FillMaterialType::worley) {
        located.entry->material.type = FillMaterialType::noise;
        located.entry->material.type_discriminator = "noise";
      }
      located.entry->material.noise = std::move(noise);
    }
    (void)apply_material_animation_patch(located.entry->material,properties);
    changed_any |= before != located.entry->material;
  }
  if (!changed_any) return properties.noise.has_value() || properties.noise_settings.has_value() || material_animation_patch_present(properties);
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_pattern_source(
    const std::vector<AppearanceEntrySelection>& selections,
    std::optional<Uuid> source) noexcept {
  if (selections.empty()) return false;
  if (source) {
    const auto* group = doc().find_group(*source);
    if (!group || !group->pattern) return false;
  }
  auto fills = locate_fills(doc(), selections);
  if (fills.size() != selections.size() ||
      std::ranges::any_of(fills, [](const LocatedFill& fill) {
        return fill.entry->material.type != FillMaterialType::pattern;
      })) return false;
  bool changed_any = false;
  for (auto& located : fills) {
    if (located.entry->material.pattern_source == source) continue;
    located.entry->material.pattern_source = source;
    changed_any = true;
  }
  if (!changed_any) return false;
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_sdf_source(
    const std::vector<AppearanceEntrySelection>& selections,
    std::optional<Uuid> source) noexcept {
  if (selections.empty()) return false;
  if (!valid_sdf_reference(doc(), optional_reference_value(source))) return false;
  auto fills = locate_fills(doc(), selections);
  if (fills.size() != selections.size() ||
      std::ranges::any_of(fills, [](const LocatedFill& fill) {
        return fill.entry->material.type != FillMaterialType::sdf_gradient;
      })) return false;
  bool changed_any = false;
  for (auto& located : fills) {
    if (located.entry->material.sdf_source == source) continue;
    located.entry->material.sdf_source = source;
    changed_any = true;
  }
  if (!changed_any) return false;
  std::vector<Uuid> changed;
  changed_owners(doc(), fills, changed);
  doc().mark_paint_changed(std::move(changed));
  return true;
}

bool AppearanceFamily::set_mapping_space(
    const std::vector<AppearanceEntrySelection>& selections,
    MappingSpace space) noexcept {
  return set_material_properties(selections,{.mapping_space=space});
}

}  // namespace vecto::core
