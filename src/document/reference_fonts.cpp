#include "vecto/core/references.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/action_result.hpp"
#include <algorithm>
#include <set>

namespace vecto::core {
namespace {
std::string font_component(const Document& document, const TextIntent& text,
    const AnimationTrack& origin, std::string_view component, double frame) {
  const auto field = text_unranged_property(origin.property);
  const auto property = origin.property.substr(0, origin.property.size() - (field.size() - 5)) + std::string(component.substr(5));
  auto value = text_animation_base(document, text.id, property);
  for (const auto& track : document.base_animation_tracks()) if (track.owner == text.id && track.property == property) {
    if (const auto sampled = sample_track(track, frame)) value = sampled;
    break;
  }
  if (value) if (const auto* name = std::get_if<std::string>(&*value)) return *name;
  return component == kTextFontFamily ? text.font.family : text.font.style;
}
}
std::vector<std::pair<std::string, std::string>> reference_font_requests(const Document& document, const TextIntent& text) {
  std::set<std::pair<std::string, std::string>> requests{{text.font.family, text.font.style}};
  for (const auto& span : text.spans) if (span.style.font) {
    const auto request = span.style.font->resolve(text.font); requests.emplace(request.family, request.style);
  }
  // Include keyed resources, even in disabled tracks, and temporarily unused bindings.
  for (const auto& track : document.base_animation_tracks()) if (track.owner == text.id) {
    const auto property = text_unranged_property(track.property);
    if (property != kTextFontFamily && property != kTextFontStyle) continue;
    for (const auto& key : track.keys) if (const auto* value = std::get_if<std::string>(&key.value)) {
      if (property == kTextFontFamily) requests.emplace(*value, font_component(document, text, track, kTextFontStyle, key.frame));
      else requests.emplace(font_component(document, text, track, kTextFontFamily, key.frame), *value);
    }
  }
  for (const auto& link : text.linked_fonts) requests.emplace(link.family, link.style);
  return {requests.begin(), requests.end()};
}
ActionResult replace_reference_fonts(Document& document, const std::vector<ReferenceUse>& uses, const std::string& family) {
  auto candidate = document;
  std::set<std::string> owners;
  for (const auto& use : uses) if (use.kind == ReferenceKind::font) owners.insert(use.owner.text());
  for (const auto& identity : owners) {
    const Uuid owner{identity};
    const auto* text = document.find_text(owner);
    if (!text || document.effective_lock(owner, LockScope::full_branch)) return {false, "Font user is locked or missing"};
    const auto selected = [&](const std::string& requested, const std::string& style) {
      return requested != family && std::ranges::any_of(uses, [&](const auto& use) {
        return use.owner == owner && use.kind == ReferenceKind::font && use.slot == requested && use.font_style == style;
      });
    };
    auto next = *text;
    const bool base_changed = selected(text->font.family, text->font.style);
    if (base_changed) next.font.family = family;
    for (auto& span : next.spans) {
      const auto original = span.style.font ? span.style.font->resolve(text->font) : text->font;
      const bool replace = selected(original.family, original.style);
      if (replace || (base_changed && (!span.style.font || !span.style.font->family))) {
        if (!span.style.font) span.style.font.emplace();
        span.style.font->family = replace ? family : original.family;
      }
    }
    std::erase_if(next.linked_fonts, [&](const auto& link) { return selected(link.family, link.style); });
    if (!candidate.replace_text(owner, std::move(next))) return {false, "Invalid replacement font"};
    for (const auto& track : document.base_animation_tracks()) if (track.owner == owner && text_unranged_property(track.property) == kTextFontFamily) {
      for (const auto& key : track.keys) if (const auto* requested = std::get_if<std::string>(&key.value);
          requested && selected(*requested, font_component(document, *text, track, kTextFontStyle, key.frame))) {
        if (!candidate.upsert_base_animation_key(owner, track.property, key.frame, family, key.interpolation, key.id))
          return {false, "Unable to replace keyed font"};
      }
    }
  }
  document = std::move(candidate); return {true, {}};
}
} // namespace vecto::core
