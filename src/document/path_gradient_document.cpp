#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

bool stop_less(const GradientStop& left, const GradientStop& right) noexcept {
  return left.offset != right.offset ? left.offset < right.offset
                                     : left.id.text() < right.id.text();
}

void sort_stops(std::vector<GradientStop>& stops) {
  std::sort(stops.begin(), stops.end(), stop_less);
}

void append_unique(std::vector<Uuid>& values, const Uuid& value) {
  if (std::ranges::find(values, value) == values.end()) values.push_back(value);
}

AppearanceEntry* locate(Document& document,
                        const AppearanceEntrySelection& selection) noexcept {
  auto* entries = document.appearance.mutable_appearance_entries(selection.target);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

bool gradient_capable(const Document& document, const Uuid& owner) noexcept {
  return document.find_path(owner) || document.find_primitive(owner);
}

bool eligible_path_stroke(const Document& document,
                          const AppearanceEntrySelection& selection,
                          const AppearanceEntry& entry) noexcept {
  if (entry.kind != AppearanceEntryKind::stroke) return false;
  if (selection.target.kind == AppearanceOwnerKind::base)
    return gradient_capable(document, selection.target.id) &&
        !document.effective_lock(selection.target.id, LockScope::hierarchy);
  const auto owners = document.appearance.style_owners(selection.target.id);
  return !owners.empty() && std::ranges::all_of(owners, [&](const Uuid& owner) {
    return gradient_capable(document, owner) &&
        !document.effective_lock(owner, LockScope::hierarchy);
  });
}

PathLengthMaterialIntent default_gradient(const AppearanceEntry& entry,
                                          PathGradientMode mode) {
  PathLengthMaterialIntent material;
  material.mode = mode;
  material.stops = {{make_uuid_v7(), 0.0, entry.color},
                    {make_uuid_v7(), 1.0, Color{255, 255, 255, 255}}};
  return material;
}

std::vector<Uuid> changed_owners(const Document& document,
                                 const AppearanceTarget& target) {
  return target.kind != AppearanceOwnerKind::style_definition
      ? std::vector<Uuid>{target.id} : document.appearance.style_owners(target.id);
}

}  // namespace

std::string_view path_gradient_mode_name(PathGradientMode mode) noexcept {
  switch (mode) {
    case PathGradientMode::linear: return "linear";
    case PathGradientMode::along_curve: return "along_curve";
    case PathGradientMode::index: return "index";
    case PathGradientMode::radial: return "radial";
    case PathGradientMode::conic: return "conic";
    case PathGradientMode::diamond: return "diamond";
    case PathGradientMode::noise: return "noise";
  }
  return {};
}

std::optional<PathGradientMode> parse_path_gradient_mode(std::string_view name) noexcept {
  for (const auto mode : {PathGradientMode::linear, PathGradientMode::along_curve,
       PathGradientMode::index, PathGradientMode::radial, PathGradientMode::conic,
       PathGradientMode::diamond, PathGradientMode::noise})
    if (path_gradient_mode_name(mode) == name) return mode;
  return std::nullopt;
}

FillMaterialType path_gradient_material_type(PathGradientMode mode) noexcept {
  switch (mode) {
    case PathGradientMode::linear: return FillMaterialType::linear_gradient;
    case PathGradientMode::radial: return FillMaterialType::radial_gradient;
    case PathGradientMode::conic: return FillMaterialType::conic_gradient;
    case PathGradientMode::diamond: return FillMaterialType::diamond_gradient;
    case PathGradientMode::noise: return FillMaterialType::noise;
    case PathGradientMode::index: return FillMaterialType::index_gradient;
    case PathGradientMode::along_curve: return FillMaterialType::solid;
  }
  return FillMaterialType::unknown;
}

FillMaterialIntent path_gradient_paint(const PathLengthMaterialIntent& value) {
  FillMaterialIntent result;
  result.type = path_gradient_material_type(value.mode);
  result.type_discriminator = std::string(fill_material_type_name(result.type));
  result.mapping_space = value.mapping_space;
  result.mapping_transform = value.mapping_transform;
  result.extend = value.extend;
  result.interpolation = value.interpolation;
  result.longest_hue_route = value.longest_hue_route;
  result.stops = value.stops;
  result.noise = value.noise;
  result.ramp_offset = value.ramp_offset;
  result.ramp_scale = value.ramp_scale;
  result.ramp_pivot = value.ramp_pivot;
  result.index_spacing = value.index_spacing;
  result.index_reverse = value.reverse;
  if (value.reverse && value.mode != PathGradientMode::index) {
    // Section shapes belong to the stop that ends them, so reversal moves them too.
    sort_stops(result.stops);
    reverse_gradient_stops(result.stops);
  }
  return result;
}

GradientRampWindow gradient_ramp_window(const PathLengthMaterialIntent& material) noexcept {
  return {material.ramp_offset, material.ramp_scale, material.ramp_pivot};
}

bool valid_path_length_material(const PathLengthMaterialIntent& value) noexcept {
  if (path_gradient_mode_name(value.mode).empty() || !is_finite(value.ramp_offset) ||
      std::abs(value.ramp_offset) > 1000000.0 || !is_finite(value.ramp_scale) ||
      value.ramp_scale < 0.001 || value.ramp_scale > 1000.0 || !is_finite(value.ramp_pivot) ||
      std::abs(value.ramp_pivot) > 1000000.0 ||
      (value.index_spacing != IndexGradientSpacing::ends && value.index_spacing != IndexGradientSpacing::loop) ||
      (value.mapping_space != MappingSpace::object_bounds && value.mapping_space != MappingSpace::world) ||
      !valid_scalar_noise_settings(value.noise)) return false;
  if (value.schema_version == 0 || value.type_discriminator.empty()) return false;
  if (value.kind == PathLengthMaterialKind::unknown)
    return value.stops.empty();
  if (value.sampling) {
    const auto& sampling = *value.sampling;
    if (sampling.raw_stops.size() < 2U || sampling.raw_stops.size() > 1024U ||
        sampling.color_count < 2U ||
        sampling.color_count > std::min<std::size_t>(256U, sampling.raw_stops.size()) ||
        !std::ranges::is_sorted(sampling.raw_stops, {}, &GradientSample::offset) ||
        !std::ranges::all_of(sampling.raw_stops, [](const GradientSample& sample) {
          return valid_color(sample.color) && is_finite(sample.offset) &&
              sample.offset >= 0.0 && sample.offset <= 1.0;
        })) return false;
  }
  if (value.type_discriminator != "path_length" || !value.opaque_payload.empty() ||
      value.stops.size() < 2 || !is_finite(value.mapping_transform.a) ||
      !is_finite(value.mapping_transform.b) || !is_finite(value.mapping_transform.c) ||
      !is_finite(value.mapping_transform.d) || !is_finite(value.mapping_transform.tx) ||
      !is_finite(value.mapping_transform.ty) ||
      (value.extend != GradientExtendMode::pad &&
       value.extend != GradientExtendMode::repeat &&
       value.extend != GradientExtendMode::reflect) ||
      blend_color_space_name(value.interpolation).empty()) return false;
  std::unordered_set<std::string> ids;
  const GradientStop* previous{};
  for (const auto& stop : value.stops) {
    if (!is_uuid_v7(stop.id.text()) || !ids.insert(stop.id.text()).second ||
        !is_finite(stop.offset) || stop.offset < 0.0 || stop.offset > 1.0 || !valid_gradient_stop_shape(stop) ||
        (previous && stop_less(stop, *previous))) return false;
    previous = &stop;
  }
  return true;
}

bool AppearanceFamily::set_path_length_material(
    const std::vector<AppearanceEntrySelection>& selections, bool enabled, PathGradientMode initial_mode) {
  if (selections.empty() || path_gradient_mode_name(initial_mode).empty()) return false;
  struct Located final { AppearanceEntrySelection selection; AppearanceEntry* entry; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection);
    const std::string key = std::to_string(static_cast<unsigned>(selection.target.kind)) +
        '|' + selection.target.id.text() + '|' + selection.entry.text();
    if (!entry || !eligible_path_stroke(doc(), selection, *entry)) return false;
    if (unique.insert(key).second) located.push_back({selection, entry});
  }
  bool changed{};
  std::vector<Uuid> owners;
  for (auto& value : located) {
    if (enabled && !value.entry->path_length_material) {
      value.entry->path_length_material = default_gradient(
          *value.entry, initial_mode);
      changed = true;
    } else if (value.entry->path_length_material && value.entry->path_length_material->enabled!=enabled) {
      value.entry->path_length_material->enabled=enabled;
      changed = true;
    }
    for (const auto& owner : changed_owners(doc(), value.selection.target))
      append_unique(owners, owner);
  }
  if (!changed) return true;
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::set_path_gradient_mode(
    const std::vector<AppearanceEntrySelection>& selections,
    PathGradientMode mode, bool create_if_missing) {
  if (selections.empty() || path_gradient_mode_name(mode).empty()) return false;
  struct Located final { AppearanceEntrySelection selection; AppearanceEntry* entry; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection);
    const std::string key = std::to_string(static_cast<unsigned>(selection.target.kind)) +
        '|' + selection.target.id.text() + '|' + selection.entry.text();
    if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
        (entry->path_length_material &&
         entry->path_length_material->kind == PathLengthMaterialKind::unknown) ||
        (!entry->path_length_material && !create_if_missing)) return false;
    if (unique.insert(key).second) located.push_back({selection, entry});
  }
  bool changed{};
  std::vector<Uuid> owners;
  for (auto& value : located) {
    if (!value.entry->path_length_material) {
      value.entry->path_length_material = default_gradient(*value.entry, mode);
      changed = true;
    } else if (value.entry->path_length_material->mode != mode) {
      value.entry->path_length_material->mode = mode;
      changed = true;
    }
    for (const auto& owner : changed_owners(doc(), value.selection.target))
      append_unique(owners, owner);
  }
  if (!changed) return true;
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::set_path_gradient_properties(
    const std::vector<AppearanceEntrySelection>& selections, const MaterialProperties& p) {
  if (selections.empty()) return false;
  std::vector<std::pair<AppearanceEntry*, PathLengthMaterialIntent>> edits;
  std::vector<Uuid> owners;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection);
    if (!entry || !eligible_path_stroke(doc(), selection, *entry) || !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    auto m = *entry->path_length_material;
    bool present{};
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) if(PRESENT) { m.MEMBER=VALUE; present=true; }
#include "vecto/core/path_material_animation_fields.inc"
#undef FIELD
    if (p.noise && p.noise_settings) return false;
    if (p.noise) { m.noise = *p.noise; present = true; }
    if (p.noise_settings) { p.noise_settings->apply(m.noise); present = true; }
    if (!present || !valid_path_length_material(m)) return false;
    edits.emplace_back(entry, std::move(m));
    for (const auto& owner : changed_owners(doc(), selection.target)) append_unique(owners, owner);
  }
  for (auto& [entry, material] : edits) entry->path_length_material = std::move(material);
  doc().mark_paint_changed(std::move(owners));
  return true;
}

Uuid AppearanceFamily::add_path_gradient_stop(const AppearanceEntrySelection& selection,
                                              double position, Color color) {
  if (!is_finite(position)) return {};
  auto* entry = locate(doc(), selection);
  if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
      !entry->path_length_material ||
      entry->path_length_material->kind == PathLengthMaterialKind::unknown) return {};
  GradientStop stop{make_uuid_v7(), std::clamp(position, 0.0, 1.0), color};
  stop.interpolation = inserted_stop_interpolation(entry->path_length_material->stops, stop.offset);
  entry->path_length_material->sampling.reset();
  entry->path_length_material->stops.push_back(stop);
  sort_stops(entry->path_length_material->stops);
  doc().mark_paint_changed(changed_owners(doc(), selection.target));
  return stop.id;
}

bool AppearanceFamily::delete_path_gradient_stops(
    const std::vector<PathGradientStopSelection>& selections) noexcept {
  if (selections.empty()) return false;
  struct Located final { const PathGradientStopSelection* selection{}; AppearanceEntry* entry{}; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  std::unordered_map<AppearanceEntry*, std::size_t> counts;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection.appearance);
    if (!entry || !eligible_path_stroke(doc(), selection.appearance, *entry) ||
        !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    const auto found = std::ranges::find(entry->path_length_material->stops,
                                        selection.stop, &GradientStop::id);
    if (found == entry->path_length_material->stops.end()) return false;
    const std::string key = selection.appearance.target.id.text() + '|' +
        selection.appearance.entry.text() + '|' + selection.stop.text();
    if (unique.insert(key).second) {
      located.push_back({&selection, entry});
      ++counts[entry];
    }
  }
  for (const auto& [entry, count] : counts)
    if (entry->path_length_material->stops.size() < count + 2) return false;
  std::vector<Uuid> owners;
  for (const auto& value : located) {
    std::erase_if(value.entry->path_length_material->stops,
                  [&](const GradientStop& stop) {
                    return stop.id == value.selection->stop;
                  });
    value.entry->path_length_material->sampling.reset();
    for (const auto& owner : changed_owners(doc(), value.selection->appearance.target))
      append_unique(owners, owner);
  }
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::move_path_gradient_stops(
    const std::vector<PathGradientStopSelection>& selections,
    double position) noexcept {
  if (selections.empty() || !is_finite(position)) return false;
  struct Located final { const PathGradientStopSelection* selection{}; AppearanceEntry* entry{}; GradientStop* stop{}; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection.appearance);
    if (!entry || !eligible_path_stroke(doc(), selection.appearance, *entry) ||
        !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    auto found = std::ranges::find(entry->path_length_material->stops,
                                  selection.stop, &GradientStop::id);
    if (found == entry->path_length_material->stops.end()) return false;
    const std::string key = selection.appearance.target.id.text() + '|' +
        selection.appearance.entry.text() + '|' + selection.stop.text();
    if (unique.insert(key).second) located.push_back({&selection, entry, &*found});
  }
  const double clamped = std::clamp(position, 0.0, 1.0);
  bool changed{};
  std::vector<Uuid> owners;
  for (auto& value : located) {
    changed |= value.stop->offset != clamped;
    if (value.stop->offset != clamped) value.entry->path_length_material->sampling.reset();
    value.stop->offset = clamped;
    for (const auto& owner : changed_owners(doc(), value.selection->appearance.target))
      append_unique(owners, owner);
  }
  if (!changed) return false;
  for (const auto& [entry, ignored] : [&] {
         std::unordered_map<AppearanceEntry*, bool> values;
         for (const auto& value : located) values[value.entry] = true;
         return values;
       }()) {
    (void)ignored;
    sort_stops(entry->path_length_material->stops);
  }
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::set_path_gradient_stop_colors(
    const std::vector<PathGradientStopSelection>& selections, Color color) noexcept {
  if (selections.empty()) return false;
  struct Located final { const PathGradientStopSelection* selection{}; AppearanceEntry* entry{}; GradientStop* stop{}; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection.appearance);
    if (!entry || !eligible_path_stroke(doc(), selection.appearance, *entry) ||
        !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    auto found = std::ranges::find(entry->path_length_material->stops,
                                  selection.stop, &GradientStop::id);
    if (found == entry->path_length_material->stops.end()) return false;
    const std::string key = selection.appearance.target.id.text() + '|' +
        selection.appearance.entry.text() + '|' + selection.stop.text();
    if (unique.insert(key).second) located.push_back({&selection, entry, &*found});
  }
  bool changed{};
  std::vector<Uuid> owners;
  for (auto& value : located) {
    changed |= value.stop->color != color;
    if (value.stop->color != color) value.entry->path_length_material->sampling.reset();
    value.stop->color = color;
    for (const auto& owner : changed_owners(doc(), value.selection->appearance.target))
      append_unique(owners, owner);
  }
  if (!changed) return false;
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::reverse_path_gradients(
    const std::vector<AppearanceEntrySelection>& selections, std::optional<bool> value) noexcept {
  if (selections.empty()) return false;
  std::vector<std::pair<AppearanceEntrySelection, AppearanceEntry*>> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection);
    if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
        !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    const std::string key = selection.target.id.text() + '|' + selection.entry.text();
    if (unique.insert(key).second) located.emplace_back(selection, entry);
  }
  std::vector<Uuid> owners;
  for (auto& [selection, entry] : located) {
    entry->path_length_material->reverse = value.value_or(!entry->path_length_material->reverse);
    for (const auto& owner : changed_owners(doc(), selection.target))
      append_unique(owners, owner);
  }
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::set_path_gradient_extend(
    const std::vector<AppearanceEntrySelection>& selections,
    GradientExtendMode extend) noexcept {
  if (selections.empty() ||
      (extend != GradientExtendMode::pad && extend != GradientExtendMode::repeat &&
       extend != GradientExtendMode::reflect)) return false;
  std::vector<std::pair<AppearanceEntrySelection, AppearanceEntry*>> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entry = locate(doc(), selection);
    if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
        !entry->path_length_material ||
        entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
    const std::string key = selection.target.id.text() + '|' + selection.entry.text();
    if (unique.insert(key).second) located.emplace_back(selection, entry);
  }
  bool changed{}; std::vector<Uuid> owners;
  for (auto& [selection, entry] : located) {
    changed |= entry->path_length_material->extend != extend;
    entry->path_length_material->extend = extend;
    for (const auto& owner : changed_owners(doc(), selection.target))
      append_unique(owners, owner);
  }
  if (!changed) return true; // an explicit no-op can still key a new frame
  doc().mark_paint_changed(std::move(owners)); return true;
}

bool AppearanceFamily::set_path_gradient_mapping(
    const AppearanceEntrySelection& selection,
    const AffineTransform& mapping) noexcept {
  if (!is_finite(mapping.a) || !is_finite(mapping.b) || !is_finite(mapping.c) ||
      !is_finite(mapping.d) || !is_finite(mapping.tx) || !is_finite(mapping.ty)) return false;
  auto* entry = locate(doc(), selection);
  if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
      !entry->path_length_material ||
      entry->path_length_material->kind == PathLengthMaterialKind::unknown) return false;
  // A sampled Linear mode can expose the axis while base intent is Along Curve.
  // Non-coordinate modes retain this matrix without using it for rendering.
  if(entry->path_length_material->mapping_transform==mapping) return true;
  entry->path_length_material->mapping_transform = mapping;
  doc().mark_paint_changed(changed_owners(doc(), selection.target)); return true;
}

bool AppearanceFamily::arrange_path_gradient_stops(
    const AppearanceEntrySelection& selection,
    GradientStopArrangement arrangement) {
  auto* entry = locate(doc(), selection);
  if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
      !entry->path_length_material ||
      entry->path_length_material->kind == PathLengthMaterialKind::unknown ||
      entry->path_length_material->stops.size() < 2U) return false;
  auto& stops = entry->path_length_material->stops;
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
  entry->path_length_material->sampling.reset();
  doc().mark_paint_changed(changed_owners(doc(), selection.target));
  return true;
}

bool AppearanceFamily::set_sampled_path_gradient(
    const AppearanceEntrySelection& selection,
    const std::vector<GradientSample>& samples, std::size_t color_count) {
  auto* entry = locate(doc(), selection);
  if (!entry || !eligible_path_stroke(doc(), selection, *entry) ||
      !entry->path_length_material ||
      entry->path_length_material->kind == PathLengthMaterialKind::unknown ||
      samples.size() < 2U || samples.size() > 1024U || color_count < 2U ||
      color_count > std::min<std::size_t>(256U, samples.size()) ||
      !std::ranges::is_sorted(samples, {}, &GradientSample::offset) ||
      !std::ranges::all_of(samples, [](const GradientSample& sample) {
        return valid_color(sample.color) && is_finite(sample.offset) &&
            sample.offset >= 0.0 && sample.offset <= 1.0;
      })) return false;
  const auto reduced = reduce_gradient_samples(samples, color_count);
  std::vector<GradientStop> value;
  for (const auto& sample : reduced) value.push_back({{}, sample.offset, sample.color});
  if (!set_gradient_value({selection}, value, true)) return false;
  entry->path_length_material->sampling = SampledGradientIntent{
      samples, static_cast<std::uint16_t>(color_count)};
  doc().mark_paint_changed(changed_owners(doc(), selection.target));
  return true;
}

}  // namespace vecto::core
