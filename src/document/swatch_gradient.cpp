// SWATCH-002 gradient swatches: stop-only resources, gradient field links and
// their evaluation-time resolution. Owners keep their own gradient geometry.
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/appearance.hpp"
#include "swatch_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <tuple>
#include <utility>

namespace vecto::core {
namespace {

constexpr std::string_view kEntryPrefix = "appearance.entry.";

AppearanceTarget owner_ref(const Document& document, const Uuid& owner, const Uuid& entry) {
  return appearance_target_holding(document, owner, entry.text());
}

template <class D> match_const_t<D, AppearanceEntry>* entry_of(D& document, const Uuid& owner, const Uuid& entry) {
  auto* entries = appearance_entries_in(document, owner_ref(document, owner, entry));
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, entry, &AppearanceEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

bool gradient_fill(const AppearanceEntry& entry) noexcept {
  return entry.kind == AppearanceEntryKind::fill && entry.material.type != FillMaterialType::solid &&
         entry.material.type != FillMaterialType::unknown;
}

bool path_gradient(const AppearanceEntry& entry) noexcept {
  return entry.kind == AppearanceEntryKind::stroke && entry.path_length_material &&
         entry.path_length_material->kind != PathLengthMaterialKind::unknown;
}

bool stop_less(const GradientStop& a, const GradientStop& b) {
  return std::tie(a.offset, a.id.text()) < std::tie(b.offset, b.id.text());
}

void append_unique(std::vector<Uuid>& values, const std::vector<Uuid>& added) {
  for (const auto& value : added)
    if (std::ranges::find(values, value) == values.end()) values.push_back(value);
}

// Owner stop tracks (whole value or component) block linking: sampled owner
// values would otherwise compete with the swatch.
bool owner_stops_animated(const Document& document, const AnimationPropertyAddress& field) {
  const auto ref = parse_gradient_field_property(field.property);
  if (!ref) return false;
  const auto prefix = std::string(kEntryPrefix) + ref->entry.text() + (ref->path ? ".path_stop." : ".stop.");
  return std::ranges::any_of(document.base_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == field.owner && track.property.starts_with(prefix);
  });
}

// Exact text encoding of resolved stops: the sample value must change only when
// the resolved gradient changes, so unchanged frames never invalidate owners.
std::string encode_stops(const std::vector<GradientStop>& stops) {
  std::string text;
  char buffer[48];
  for (const auto& stop : stops) {
    text += stop.id.text();
    for (const double value : {stop.offset, stop.color.red, stop.color.green, stop.color.blue,
                               stop.color.alpha, stop.color.black, stop.midpoint,
                               static_cast<double>(stop.interpolation)}) {
      std::snprintf(buffer, sizeof buffer, ",%a", value);
      text += buffer;
    }
    text += ',' + std::to_string(static_cast<int>(stop.color.space)) + ',' + stop.color.ink.text() + ';';
  }
  return text;
}

std::optional<std::vector<GradientStop>> decode_stops(std::string_view text) {
  std::vector<GradientStop> stops;
  while (!text.empty()) {
    const auto end = text.find(';');
    if (end == std::string_view::npos) return std::nullopt;
    const std::string item(text.substr(0, end));
    text.remove_prefix(end + 1);
    const auto comma = item.find(',');
    if (comma == std::string::npos) return std::nullopt;
    GradientStop stop;
    stop.id = Uuid{item.substr(0, comma)};
    const char* cursor = item.c_str() + comma;
    double values[8]{};
    for (auto& value : values) {
      if (*cursor != ',') return std::nullopt;
      char* next{};
      value = std::strtod(cursor + 1, &next);
      cursor = next;
    }
    if (*cursor != ',') return std::nullopt;
    stop.offset = values[0];
    stop.color = {values[1], values[2], values[3], values[4],
                  static_cast<ColorSpace>(std::atoi(cursor + 1))};
    stop.color.black = values[5];
    stop.midpoint = values[6];
    if (values[7] < 0.0 || values[7] > static_cast<double>(GradientStopInterpolation::sharp)) return std::nullopt;
    stop.interpolation = static_cast<GradientStopInterpolation>(static_cast<int>(values[7]));
    const auto ink_separator = item.find(',', static_cast<std::size_t>(cursor - item.c_str()) + 1);
    if (ink_separator == std::string::npos) return std::nullopt;
    const auto ink = item.substr(ink_separator + 1);
    if (!ink.empty() && !is_uuid_v7(ink)) return std::nullopt;
    stop.color.ink = Uuid{ink};
    stops.push_back(std::move(stop));
  }
  return stops;
}

}  // namespace

std::string swatch_stop_property(const Uuid& stop, std::string_view field) {
  return std::string(kSwatchStopPrefix) + stop.text() + '.' + std::string(field);
}

std::string gradient_field_property(const Uuid& entry, bool path) {
  return std::string(kEntryPrefix) + entry.text() + (path ? ".path_gradient" : ".gradient");
}

std::optional<GradientFieldRef> parse_gradient_field_property(std::string_view property) {
  if (!property.starts_with(kEntryPrefix)) return std::nullopt;
  property.remove_prefix(kEntryPrefix.size());
  const auto dot = property.find('.');
  if (dot == std::string_view::npos || dot == 0) return std::nullopt;
  GradientFieldRef ref{Uuid{std::string(property.substr(0, dot))}, false};
  const auto tail = property.substr(dot + 1);
  if (tail == "gradient" || tail.starts_with("stop.")) return ref;
  if (tail == "path_gradient" || tail.starts_with("path_stop.")) { ref.path = true; return ref; }
  return std::nullopt;
}

template <class D> match_const_t<D, std::vector<GradientStop>>* gradient_field_stops_in(
    D& document, const AnimationPropertyAddress& address) {
  const auto ref = parse_gradient_field_property(address.property);
  auto* entry = ref ? entry_of(document, address.owner, ref->entry) : nullptr;
  if (!entry) return nullptr;
  if (ref->path) return path_gradient(*entry) ? &entry->path_length_material->stops : nullptr;
  return gradient_fill(*entry) ? &entry->material.stops : nullptr;
}
const std::vector<GradientStop>* gradient_field_stops(const Document& document,
                                                      const AnimationPropertyAddress& address) {
  return gradient_field_stops_in(document, address);
}
std::vector<GradientStop>* mutable_gradient_field_stops(Document& document, const AnimationPropertyAddress& address) {
  return gradient_field_stops_in(document, address);
}

const GradientSwatchLink* gradient_swatch_link(const Document& document,
                                               const AnimationPropertyAddress& address) {
  const auto& links = document.swatches.swatches().gradient_links;
  if (links.empty()) return nullptr;
  const auto ref = parse_gradient_field_property(address.property);
  if (!ref) return nullptr;
  const AnimationPropertyAddress field{address.owner, gradient_field_property(ref->entry, ref->path)};
  const auto found = std::ranges::find(links, field, &GradientSwatchLink::target);
  return found == links.end() ? nullptr : &*found;
}

std::optional<Uuid> linked_swatch_id(const Document& document, const AnimationPropertyAddress& address) {
  if (const auto* link = swatch_link(document, address)) return link->swatch;
  const auto ref = parse_gradient_field_property(address.property);
  if (!ref || address.property != gradient_field_property(ref->entry, ref->path)) return std::nullopt;
  const auto* link = gradient_swatch_link(document, address);
  return link ? std::optional{link->swatch} : std::nullopt;
}

std::optional<AnimationPropertyAddress> linked_gradient_stop_address(
    const Document& document, const AnimationPropertyAddress& address) {
  const auto ref = parse_gradient_field_property(address.property);
  if (!ref) return std::nullopt;
  const auto marker = std::string(kEntryPrefix) + ref->entry.text() + (ref->path ? ".path_stop." : ".stop.");
  if (!address.property.starts_with(marker)) return std::nullopt;
  const auto* link = gradient_swatch_link(document, address);
  if (!link) return std::nullopt;
  return AnimationPropertyAddress{link->swatch,
                                  std::string(kSwatchStopPrefix) + address.property.substr(marker.size())};
}

bool swatch_linked_field(const Document& document, const AnimationPropertyAddress& address) {
  return swatch_link(document, address) || gradient_swatch_link(document, address);
}

std::optional<AnimationPropertyAddress> gradient_apply_field(const Document& document,
                                                             const AnimationPropertyAddress& address) {
  if (const auto ref = parse_gradient_field_property(address.property);
      ref && address.property == gradient_field_property(ref->entry, ref->path))
    return address;
  const auto color = canonical_color_address(document, address);
  constexpr std::string_view suffix = ".color";
  if (!color.property.starts_with(kEntryPrefix) || !color.property.ends_with(suffix)) return std::nullopt;
  const Uuid id{color.property.substr(kEntryPrefix.size(),
                                      color.property.size() - kEntryPrefix.size() - suffix.size())};
  const auto* entry = entry_of(document, color.owner, id);
  if (!entry) return std::nullopt;
  if (entry->kind == AppearanceEntryKind::fill && entry->material.type != FillMaterialType::unknown)
    return AnimationPropertyAddress{color.owner, gradient_field_property(id, false)};
  if (path_gradient(*entry)) return AnimationPropertyAddress{color.owner, gradient_field_property(id, true)};
  return std::nullopt;
}

bool gradient_swatch_linkable(const Document& document, const AnimationPropertyAddress& field) {
  const auto ref = parse_gradient_field_property(field.property);
  if (!ref || field.property != gradient_field_property(ref->entry, ref->path) ||
      document.swatches.find_swatch(field.owner))
    return false;
  const auto* entry = entry_of(document, field.owner, ref->entry);
  if (!entry || (ref->path ? !path_gradient(*entry) : (entry->kind != AppearanceEntryKind::fill ||
                                                      entry->material.type == FillMaterialType::unknown)))
    return false;
  if (gradient_swatch_link(document, field)) return true;  // Relinking only swaps the reference.
  if (owner_stops_animated(document, field)) return false;
  // Owner locks: the entry's color address carries the same lock rules.
  const AnimationPropertyAddress color{field.owner, appearance_color_animation_property(ref->entry)};
  return swatch_link(document, color) || animation_component_editable(document, color);
}

bool valid_swatch_stops(const std::vector<GradientStop>& stops) noexcept {
  if (stops.size() < 2 || stops.size() > 256) return false;
  for (std::size_t index = 0; index < stops.size(); ++index) {
    const auto& stop = stops[index];
    if (!is_uuid_v7(stop.id.text()) || !std::isfinite(stop.offset) || stop.offset < 0.0 || stop.offset > 1.0 ||
        !valid_color(stop.color) || !valid_gradient_stop_shape(stop))
      return false;
    for (std::size_t other = 0; other < index; ++other)
      if (stops[other].id == stop.id) return false;
  }
  return true;
}

std::optional<std::vector<GradientStop>> sampled_gradient_swatch_stops(const Document& document,
                                                                       const Uuid& id, double frame) {
  const auto* swatch = document.swatches.find_swatch(id);
  if (!swatch || swatch->kind != SwatchKind::gradient) return std::nullopt;
  auto stops = swatch->stops;
  for (auto& stop : stops) {
    if (std::isfinite(frame))
      if (const auto* track = document.find_base_animation_track(id, swatch_stop_property(stop.id, "offset")))
        if (const auto value = sample_track(*track, frame))
          if (const auto* number = std::get_if<double>(&*value); number && std::isfinite(*number))
            stop.offset = std::clamp(*number, 0.0, 1.0);
    if (std::isfinite(frame)) {
      if (const auto* track = document.find_base_animation_track(id, swatch_stop_property(stop.id, "midpoint")))
        if (const auto value = sample_track(*track, frame))
          if (const auto* number = std::get_if<double>(&*value); number && std::isfinite(*number))
            stop.midpoint = std::clamp(*number, kGradientMidpointMinimum, kGradientMidpointMaximum);
      if (const auto* track = document.find_base_animation_track(id, swatch_stop_property(stop.id, "interpolation")))
        if (const auto value = sample_track(*track, frame))
          if (const auto* name = std::get_if<std::string>(&*value))
            if (const auto interpolation = parse_gradient_stop_interpolation(*name)) stop.interpolation = *interpolation;
    }
    const auto color_property = swatch_stop_property(stop.id, "color");
    if (const auto* link = swatch_link(document, {id, color_property}))
      stop.color = sampled_swatch_color(document, link->swatch, frame).value_or(link->resolved);
    else if (const auto color = sampled_color_property(document, id, color_property, stop.color, frame))
      stop.color = *color;
  }
  std::ranges::stable_sort(stops, stop_less);
  return stops;
}

std::optional<std::vector<GradientStop>> linked_gradient_value(
    const Document& document, const AnimationPropertyAddress& address, double frame) {
  const auto* link = gradient_swatch_link(document, address);
  if (!link) return std::nullopt;
  if (auto stops = sampled_gradient_swatch_stops(document, link->swatch, frame)) return stops;
  return link->resolved;
}

void append_gradient_link_samples(const Document& document, double frame, std::vector<AnimationSample>& samples,
                                  const std::function<bool(const Uuid&)>& include_owner) {
  std::vector<std::pair<const Uuid*, std::optional<std::string>>> resolved;
  for (const auto& link : document.swatches.swatches().gradient_links) {
    if (include_owner && !include_owner(link.target.owner)) continue;
    if (!gradient_field_stops(document, link.target)) continue;  // Dormant: entry removed or not a gradient.
    auto cached = std::ranges::find_if(resolved, [&](const auto& item) { return *item.first == link.swatch; });
    if (cached == resolved.end()) {
      const auto stops = sampled_gradient_swatch_stops(document, link.swatch, frame);
      resolved.emplace_back(&link.swatch, stops ? std::optional{encode_stops(*stops)} : std::nullopt);
      cached = std::prev(resolved.end());
    }
    if (!cached->second) continue;
    samples.push_back({Uuid{std::string(kSwatchLinkTrackPrefix) + link.target.owner.text() + '|' + link.target.property},
                       link.target.owner, link.target.property, *cached->second});
  }
}

bool apply_gradient_swatch_link_sample(Document& document, const AnimationSample& sample) {
  if (!swatch_link_sample(sample)) return false;
  const auto ref = parse_gradient_field_property(sample.property);
  const auto* text = std::get_if<std::string>(&sample.value);
  if (!ref || !text || sample.property != gradient_field_property(ref->entry, ref->path)) return false;
  auto stops = decode_stops(*text);
  auto* target = mutable_gradient_field_stops(document, {sample.owner, sample.property});
  if (!stops || stops->size() < 2 || !target) return false;
  *target = std::move(*stops);
  auto& entry = *entry_of(document, sample.owner, ref->entry);
  if (ref->path) entry.path_length_material->sampling.reset();
  else entry.material.sampling.reset();
  return true;
}

void SwatchFamily::refresh_gradient_link_values() {
  for (auto& link : doc().swatches_->gradient_links)
    if (auto stops = sampled_gradient_swatch_stops(doc(), link.swatch, std::nan(""))) link.resolved = std::move(*stops);
}

bool SwatchFamily::set_swatch_stops(const Uuid& id, std::vector<GradientStop> stops) {
  const auto found = std::ranges::find(doc().swatches_->swatches, id, &SwatchIntent::id);
  if (found == doc().swatches_->swatches.end() || found->kind != SwatchKind::gradient) return false;
  for (auto& stop : stops) if (stop.id.empty()) stop.id = make_uuid_v7();
  std::ranges::stable_sort(stops, stop_less);
  if (!valid_swatch_stops(stops)) return false;
  std::vector<std::string> removed;
  for (const auto& stop : found->stops)
    if (std::ranges::find(stops, stop.id, &GradientStop::id) == stops.end())
      removed.push_back(std::string(kSwatchStopPrefix) + stop.id.text() + '.');
  const auto removed_property = [&](std::string_view property) {
    return std::ranges::any_of(removed, [&](const std::string& prefix) { return property.starts_with(prefix); });
  };
  // Do not silently discard animation when an edit removes an animated stop.
  if (std::ranges::any_of(doc().base_animation_tracks(), [&](const AnimationTrack& track) {
        return track.owner == id && removed_property(track.property);
      }))
    return false;
  if (found->stops == stops) return true;
  std::erase_if(doc().swatches_->links, [&](const SwatchLink& link) {
    return link.target.owner == id && removed_property(link.target.property);
  });
  found->color = stops.front().color;
  found->stops = std::move(stops);
  refresh_gradient_link_values();
  doc().mark_paint_changed(swatch_using_objects(doc(), id));
  return true;
}

std::size_t SwatchFamily::link_gradient_swatch(const Uuid& swatch_id,
                                               const std::vector<AnimationPropertyAddress>& targets) {
  const auto* swatch = find_swatch(swatch_id);
  if (!swatch || swatch->kind != SwatchKind::gradient || swatch->type == SwatchType::plain) return 0;
  const auto resolved = sampled_gradient_swatch_stops(doc(), swatch_id, std::nan(""));
  if (!resolved) return 0;
  std::vector<Uuid> owners;
  std::size_t linked = 0;
  for (const auto& requested : targets) {
    const auto field = gradient_apply_field(doc(), requested);
    if (!field || !gradient_swatch_linkable(doc(), *field)) continue;
    if (!gradient_field_stops(doc(), *field)) {
      // A solid Fill becomes a linear gradient; its dormant color link is made unique.
      const auto ref = parse_gradient_field_property(field->property);
      const AnimationPropertyAddress color{field->owner, appearance_color_animation_property(ref->entry)};
      if (swatch_link(doc(), color)) (void)unlink_swatch({color});
      if (!doc().appearance.set_fill_material_type({{owner_ref(doc(), field->owner, ref->entry), ref->entry}},
                                  FillMaterialType::linear_gradient) ||
          !gradient_field_stops(doc(), *field))
        continue;
    }
    const auto existing = std::ranges::find(doc().swatches_->gradient_links, *field, &GradientSwatchLink::target);
    if (existing != doc().swatches_->gradient_links.end()) {
      if (existing->swatch == swatch_id) continue;
      existing->swatch = swatch_id;
      existing->resolved = *resolved;
    } else {
      doc().swatches_->gradient_links.push_back({*field, swatch_id, *resolved});
    }
    ++linked;
    append_unique(owners, animation_affected_owners(doc(), field->owner));
  }
  if (linked) doc().mark_paint_changed(std::move(owners));
  return linked;
}

std::size_t SwatchFamily::unlink_gradient_swatch(const std::vector<AnimationPropertyAddress>& targets,
                                                double frame) {
  std::vector<Uuid> owners;
  std::size_t unlinked = 0;
  for (const auto& requested : targets) {
    const auto* link = gradient_swatch_link(doc(), requested);
    if (!link) continue;
    const auto target = link->target;
    auto value = sampled_gradient_swatch_stops(doc(), link->swatch, frame).value_or(link->resolved);
    std::erase_if(doc().swatches_->gradient_links, [&](const GradientSwatchLink& item) { return item.target == target; });
    // Keep the resolved stops as local intent, with fresh owner stop identities.
    if (auto* stops = mutable_gradient_field_stops(doc(), target)) {
      for (auto& stop : value) stop.id = make_uuid_v7();
      *stops = std::move(value);
      const auto ref = parse_gradient_field_property(target.property);
      auto& entry = *entry_of(doc(), target.owner, ref->entry);
      if (ref->path) entry.path_length_material->sampling.reset();
      else entry.material.sampling.reset();
    }
    ++unlinked;
    append_unique(owners, animation_affected_owners(doc(), target.owner));
  }
  if (unlinked) doc().mark_paint_changed(std::move(owners));
  return unlinked;
}

namespace {
// The appearance entry a color or gradient field address belongs to, and whether
// the address is a gradient field (null: not an appearance entry field).
std::pair<const AppearanceEntry*, std::optional<GradientFieldRef>> use_entry(const Document& document,
                                                                            const AnimationPropertyAddress& use) {
  if (const auto ref = parse_gradient_field_property(use.property);
      ref && use.property == gradient_field_property(ref->entry, ref->path))
    return {entry_of(document, use.owner, ref->entry), ref};
  const auto color = canonical_color_address(document, use);
  constexpr std::string_view suffix = ".color";
  if (!color.property.starts_with(kEntryPrefix) || !color.property.ends_with(suffix)) return {};
  const Uuid id{color.property.substr(kEntryPrefix.size(), color.property.size() - kEntryPrefix.size() - suffix.size())};
  return {entry_of(document, color.owner, id), std::nullopt};
}

bool enabled_path_gradient(const AppearanceEntry& entry) noexcept {
  return path_gradient(entry) && entry.path_length_material->enabled;
}
}  // namespace

bool swatch_use_active(const Document& document, const AnimationPropertyAddress& use) {
  const auto [entry, gradient] = use_entry(document, use);
  if (!entry) return !gradient;
  if (gradient) return gradient->path ? enabled_path_gradient(*entry) : gradient_fill(*entry);
  return !gradient_fill(*entry) && !enabled_path_gradient(*entry);
}

AnimationPropertyAddress visible_paint_address(const Document& document, const AnimationPropertyAddress& address) {
  if (swatch_use_active(document, address)) return address;
  const auto field = gradient_apply_field(document, address);
  return field && swatch_use_active(document, *field) ? *field : address;
}

std::vector<InactiveSwatchLink> inactive_swatch_links(const Document& document) {
  std::vector<InactiveSwatchLink> result;
  const auto add = [&](const AnimationPropertyAddress& target, const Uuid& swatch, bool gradient) {
    if (use_entry(document, target).first && !swatch_use_active(document, target))
      result.push_back({target, swatch, gradient});
  };
  for (const auto& link : document.swatches.swatches().links) add(link.target, link.swatch, false);
  for (const auto& link : document.swatches.swatches().gradient_links) add(link.target, link.swatch, true);
  return result;
}

}  // namespace vecto::core
