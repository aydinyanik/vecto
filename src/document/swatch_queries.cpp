#include "vecto/core/color_animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/appearance.hpp"
#include "swatch_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {

constexpr std::array kSwatchTypes{SwatchType::global, SwatchType::plain, SwatchType::spot};
constexpr std::array kSwatchKinds{SwatchKind::color, SwatchKind::gradient};

bool animated_color(const Document& document, const AnimationPropertyAddress& address) {
  if (document.find_base_animation_track(address.owner, address.property)) return true;
  return std::ranges::any_of(kColorAnimationComponents, [&](ColorAnimationComponent component) {
    return document.find_base_animation_track(
        address.owner, color_component_animation_property(address.property, component)) != nullptr;
  });
}

bool live_color(const Document& document, const AnimationPropertyAddress& address) {
  return animatable_property_type(document, address.owner, address.property) ==
      AnimationValueType::color;
}

std::optional<Color> sample_color_track(const Document& document, const Uuid& owner,
                                        std::string_view property, double frame) {
  const auto* track = document.find_base_animation_track(owner, property);
  if (!track || !std::isfinite(frame)) return std::nullopt;
  const auto value = sample_track(*track, frame);
  if (const auto* color = value ? std::get_if<Color>(&*value) : nullptr) return *color;
  return std::nullopt;
}

// Hue bands of 30 degrees; chroma below this OKLCH threshold counts as neutral.
constexpr double kNeutralChroma = 0.02;
constexpr double kHueBand = 30.0;

}  // namespace

std::string_view swatch_type_name(SwatchType type) noexcept {
  switch (type) {
    case SwatchType::plain: return "plain";
    case SwatchType::spot: return "spot";
    case SwatchType::global: break;
  }
  return "global";
}
std::optional<SwatchType> parse_swatch_type(std::string_view name) noexcept {
  for (const auto type : kSwatchTypes) if (swatch_type_name(type) == name) return type;
  return std::nullopt;
}
std::string_view swatch_kind_name(SwatchKind kind) noexcept {
  return kind == SwatchKind::gradient ? "gradient" : "color";
}
std::optional<SwatchKind> parse_swatch_kind(std::string_view name) noexcept {
  for (const auto kind : kSwatchKinds) if (swatch_kind_name(kind) == name) return kind;
  return std::nullopt;
}

bool valid_swatches(const Document& document) noexcept {
  const auto& state = document.swatches.swatches();
  std::vector<std::string_view> ids;
  const auto fresh = [&](const Uuid& id) {
    if (!is_uuid_v7(id.text()) || std::ranges::find(ids, std::string_view(id.text())) != ids.end())
      return false;
    ids.push_back(id.text());
    return true;
  };
  for (const auto& group : state.groups)
    if (!fresh(group.id) || group.name.empty()) return false;
  for (const auto& swatch : state.swatches)
    if (!fresh(swatch.id) || swatch.name.empty() || !valid_color(swatch.color) ||
        (swatch.kind == SwatchKind::color ? !swatch.stops.empty() : !valid_swatch_stops(swatch.stops)) ||
        (!swatch.group.empty() && !document.swatches.find_swatch_group(swatch.group)))
      return false;
  for (std::size_t index = 0; index < state.links.size(); ++index) {
    const auto& link = state.links[index];
    const auto* swatch = document.swatches.find_swatch(link.swatch);
    const auto* owner = document.swatches.find_swatch(link.target.owner);
    // Only gradient swatch stop colors may link, and only to color swatches.
    const bool stop_color = owner && owner->kind == SwatchKind::gradient &&
        link.target.property.starts_with(kSwatchStopPrefix) && link.target.property.ends_with(".color");
    if (!swatch || swatch->type == SwatchType::plain || swatch->kind != SwatchKind::color ||
        !valid_color(link.resolved) || !is_uuid_v7(link.target.owner.text()) ||
        link.target.property.empty() || (owner && !stop_color))
      return false;
    for (std::size_t other = 0; other < index; ++other)
      if (state.links[other].target == link.target) return false;
  }
  for (std::size_t index = 0; index < state.gradient_links.size(); ++index) {
    const auto& link = state.gradient_links[index];
    const auto* swatch = document.swatches.find_swatch(link.swatch);
    const auto field = parse_gradient_field_property(link.target.property);
    if (!swatch || swatch->type == SwatchType::plain || swatch->kind != SwatchKind::gradient ||
        !valid_swatch_stops(link.resolved) || !is_uuid_v7(link.target.owner.text()) || !field ||
        link.target.property != gradient_field_property(field->entry, field->path) ||
        document.swatches.find_swatch(link.target.owner))
      return false;
    for (std::size_t other = 0; other < index; ++other)
      if (state.gradient_links[other].target == link.target) return false;
  }
  return state.recent.size() <= kRecentColorLimit &&
      std::ranges::all_of(state.recent, [](const Color& color) { return valid_color(color); });
}

const SwatchLink* swatch_link(const Document& document, const AnimationPropertyAddress& address) {
  const auto& links = document.swatches.swatches().links;
  if (links.empty()) return nullptr;
  auto target = canonical_color_address(document, address);
  if (const auto component = parse_color_component_property(target.property))
    target.property = std::string(component->color_property);
  const auto found = std::ranges::find(links, target, &SwatchLink::target);
  return found == links.end() ? nullptr : &*found;
}

std::vector<AnimationPropertyAddress> swatch_uses(const Document& document, const Uuid& swatch) {
  std::vector<AnimationPropertyAddress> result;
  for (const auto& link : document.swatches.swatches().links)
    if (link.swatch == swatch && live_color(document, link.target)) result.push_back(link.target);
  // Gradient fields linked to a gradient swatch (SWATCH-002).
  for (const auto& link : document.swatches.swatches().gradient_links)
    if (link.swatch == swatch && gradient_field_stops(document, link.target)) result.push_back(link.target);
  return result;
}

std::size_t swatch_use_count(const Document& document, const Uuid& swatch) {
  return swatch_uses(document, swatch).size();
}

std::vector<std::size_t> swatch_use_counts(const Document& document, const std::vector<Uuid>& swatches) {
  // Same tests as swatch_uses, applied only to links of the requested swatches.
  std::vector<std::size_t> counts(swatches.size(), 0);
  std::unordered_map<Uuid, std::size_t> slot;
  slot.reserve(swatches.size());
  for (std::size_t index = 0; index < swatches.size(); ++index) slot.try_emplace(swatches[index], index);
  const auto& library = document.swatches.swatches();
  for (const auto& link : library.links)
    if (const auto found = slot.find(link.swatch); found != slot.end() && live_color(document, link.target))
      ++counts[found->second];
  for (const auto& link : library.gradient_links)
    if (const auto found = slot.find(link.swatch); found != slot.end() && gradient_field_stops(document, link.target))
      ++counts[found->second];
  // A repeated id reports the count of its first position.
  for (std::size_t index = 0; index < swatches.size(); ++index) counts[index] = counts[slot.at(swatches[index])];
  return counts;
}

std::vector<Uuid> swatch_using_objects(const Document& document, const Uuid& swatch) {
  std::vector<Uuid> result;
  for (const auto& use : swatch_uses(document, swatch))
    for (const auto& owner : animation_affected_owners(document, use.owner))
      if (std::ranges::find(result, owner) == result.end()) result.push_back(owner);
  return result;
}

bool swatch_linkable(const Document& document, const AnimationPropertyAddress& requested) {
  const auto address = canonical_color_address(document, requested);
  // A gradient swatch stop color may link to a color swatch; other swatch values may not.
  const auto* owner = document.swatches.find_swatch(address.owner);
  // 3D material and light colors stay inside the rendering space through their own
  // validated edits and keys (solid_color.hpp); a swatch link would bypass that.
  if ((owner && (owner->kind != SwatchKind::gradient || !address.property.starts_with(kSwatchStopPrefix))) ||
      parse_color_component_property(address.property) || rendering_color_property(address.property) ||
      !live_color(document, address) || animated_color(document, address))
    return false;
  // A linked target was editable when linked; relinking only swaps the reference.
  return swatch_link(document, address) || animation_component_editable(document, address);
}

std::optional<AnimationPropertyAddress> swatch_animation_address(const Document& document,
                                                                const AnimationPropertyAddress& address) {
  const auto* link = swatch_link(document, address);
  const auto* swatch = link ? document.swatches.find_swatch(link->swatch) : nullptr;
  if (!swatch || swatch->kind != SwatchKind::color) return std::nullopt;
  std::string property(kSwatchColorProperty);
  if (const auto component = parse_color_component_property(address.property))
    property = color_component_animation_property(property, component->component);
  return AnimationPropertyAddress{swatch->id, std::move(property)};
}

std::vector<AnimationTrack> color_field_tracks(const Document& document, const AnimationPropertyAddress& requested) {
  const auto address = canonical_color_address(document, requested);
  std::vector<AnimationTrack> tracks;
  if (const auto* track = document.find_base_animation_track(address.owner, address.property)) tracks.push_back(*track);
  for (const auto component : kColorAnimationComponents)
    if (const auto* track = document.find_base_animation_track(
            address.owner, color_component_animation_property(address.property, component)))
      tracks.push_back(*track);
  return tracks;
}

bool swatch_link_source_eligible(const Document& document, const AnimationPropertyAddress& requested) {
  const auto address = canonical_color_address(document, requested);
  if (const auto* link = swatch_link(document, address)) {
    const auto* swatch = document.swatches.find_swatch(link->swatch);
    if (swatch && swatch->type != SwatchType::plain) return true;
  }
  const auto tracks = color_field_tracks(document, address);
  if (tracks.empty()) return swatch_linkable(document, address);
  // Its keys would move onto the new swatch: judge the field without them.
  Document candidate = document;
  for (const auto& track : tracks)
    if (!candidate.delete_animation_track(track.id)) return false;
  return swatch_linkable(candidate, address);
}

std::vector<AnimationPropertyAddress> document_color_addresses(const Document& document) {
  std::vector<AnimationPropertyAddress> result;
  const auto add_entries = [&](const Uuid& owner, const std::vector<AppearanceEntry>& entries) {
    for (const auto& entry : entries)
      if (entry.material.type == FillMaterialType::solid)
        result.push_back({owner, appearance_color_animation_property(entry.id)});
  };
  for (const auto& appearance : document.appearance.appearances()) add_entries(appearance.owner, appearance.base_entries);
  for (const auto& definition : document.appearance.style_definitions()) add_entries(definition.id, definition.entries);
  return result;
}

std::vector<Color> document_colors(const Document& document) {
  std::vector<Color> result;
  for (const auto& address : document_color_addresses(document)) {
    if (swatch_link(document, address)) continue;
    const auto value = animation_base_value(document, address.owner, address.property);
    const auto* color = value ? std::get_if<Color>(&*value) : nullptr;
    if (color && std::ranges::find(result, *color) == result.end()) result.push_back(*color);
  }
  return result;
}

std::optional<Color> sampled_swatch_color(const Document& document, const Uuid& id, double frame) {
  const auto* swatch = document.swatches.find_swatch(id);
  if (!swatch || swatch->kind != SwatchKind::color) return std::nullopt;
  return sampled_color_property(document, id, kSwatchColorProperty, swatch->color, frame);
}

std::optional<Color> sampled_color_property(const Document& document, const Uuid& id,
                                            std::string_view property, Color base, double frame) {
  auto color = sample_color_track(document, id, property, frame).value_or(base);
  // Whole-color first, then independent OKLCH/alpha channels (ANIM-002 order).
  std::optional<OklchColor> channels;
  bool rgb = false;
  for (const auto component : kColorAnimationComponents) {
    const auto* track = std::isfinite(frame) ? document.find_base_animation_track(
        id, color_component_animation_property(property, component)) : nullptr;
    const auto value = track ? sample_track(*track, frame) : std::nullopt;
    const auto* number = value ? std::get_if<double>(&*value) : nullptr;
    if (!number || !std::isfinite(*number)) continue;
    if (!channels) channels = animation_oklch(color);
    color_component(*channels, component) = component == ColorAnimationComponent::alpha
        ? std::clamp(*number, 0.0, 1.0) : component == ColorAnimationComponent::chroma
        ? std::max(0.0, *number) : *number;
    rgb |= component != ColorAnimationComponent::alpha;
  }
  if (channels) {
    const auto alpha = channels->alpha;
    if (rgb) color = color_in_space(animation_rgb(*channels), color.space);
    color.alpha = alpha;
  }
  return valid_color(color) ? std::optional{color} : std::nullopt;
}

std::optional<Color> linked_color_value(const Document& document, const AnimationPropertyAddress& address) {
  const auto* link = swatch_link(document, address);
  const auto* swatch = link ? document.swatches.find_swatch(link->swatch) : nullptr;
  return swatch ? std::optional{swatch->color} : std::nullopt;
}

std::vector<Uuid> sorted_swatch_ids(const Document& document, SwatchSort sort) {
  struct Entry { Uuid id; std::size_t group; std::size_t order; OklchColor color; };
  const auto& state = document.swatches.swatches();
  std::vector<Entry> entries;
  for (std::size_t index = 0; index < state.swatches.size(); ++index) {
    const auto& swatch = state.swatches[index];
    const auto group = std::ranges::find(state.groups, swatch.group, &SwatchGroupIntent::id);
    entries.push_back({swatch.id, static_cast<std::size_t>(group - state.groups.begin()), index,
                       animation_oklch(swatch.color)});
  }
  const auto neutral = [](const Entry& entry) { return entry.color.chroma < kNeutralChroma; };
  const auto band = [](const Entry& entry) { return static_cast<int>(entry.color.hue / kHueBand); };
  std::ranges::stable_sort(entries, [&](const Entry& a, const Entry& b) {
    if (a.group != b.group) return a.group < b.group;  // Sorting stays within groups.
    switch (sort) {
      case SwatchSort::manual: return a.order < b.order;
      case SwatchSort::luma: return a.color.lightness > b.color.lightness;
      case SwatchSort::hue:
        if (neutral(a) != neutral(b)) return neutral(b);
        return neutral(a) ? a.color.lightness > b.color.lightness : a.color.hue < b.color.hue;
      case SwatchSort::hue_then_luma:
        if (neutral(a) != neutral(b)) return neutral(b);
        if (!neutral(a) && band(a) != band(b)) return band(a) < band(b);
        return a.color.lightness > b.color.lightness;
    }
    return false;
  });
  std::vector<Uuid> result;
  result.reserve(entries.size());
  for (auto& entry : entries) result.push_back(std::move(entry.id));
  return result;
}

void append_swatch_link_samples(const Document& document, double frame,
                                std::vector<AnimationSample>& samples,
                                const std::function<bool(const Uuid&)>& include_owner) {
  const auto& links = document.swatches.swatches().links;
  std::vector<std::pair<const Uuid*, std::optional<Color>>> resolved;
  for (const auto& link : links) {
    if (include_owner && !include_owner(link.target.owner)) continue;
    if (!live_color(document, link.target)) continue;  // Dormant: entry/owner removed.
    auto cached = std::ranges::find_if(resolved, [&](const auto& item) { return *item.first == link.swatch; });
    if (cached == resolved.end()) {
      resolved.emplace_back(&link.swatch, sampled_swatch_color(document, link.swatch, frame));
      cached = std::prev(resolved.end());
    }
    if (!cached->second) continue;
    auto value = *cached->second;
    // A Spot swatch is a named ink: its uses carry the ink identity at their own
    // tint, never the alternate color (docs/features/pdf-export.md 4.2).
    if (const auto* swatch = document.swatches.find_swatch(link.swatch); swatch && swatch->type == SwatchType::spot) {
      double tint = 1.0, alpha = value.alpha;
      if (const auto base = animation_base_value(document, link.target.owner, link.target.property))
        if (const auto* color = std::get_if<Color>(&*base); color && color_space_ink(color->space) && color->ink == link.swatch) {
          tint = color->red;
          alpha = color->alpha;
        }
      value = ink_color(link.swatch, tint, alpha);
    }
    samples.push_back({Uuid{std::string(kSwatchLinkTrackPrefix) + link.target.owner.text() + '|' + link.target.property},
                       link.target.owner, link.target.property, value});
  }
  append_gradient_link_samples(document, frame, samples, include_owner);
}

bool swatch_link_sample(const AnimationSample& sample) noexcept {
  return sample.track.text().starts_with(kSwatchLinkTrackPrefix);
}

}  // namespace vecto::core
