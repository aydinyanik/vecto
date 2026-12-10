#pragma once
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
inline bool text_has_local_typography(const EditorServices& editor, const TextIntent& text,
                                      std::string_view property) {
  return std::ranges::any_of(text.spans, [&](const auto& span) {
    const auto& style = span.style;
    if (property == kTextSize) return style.size.has_value();
    if (property == kTextFontFamily) return style.font && style.font->family.has_value();
    if (property == kTextFontStyle) return style.font && style.font->style.has_value();
    if (property == kTextFontWeight) return style.font && style.font->weight.has_value();
    if (property == kTextFontStretch) return style.font && style.font->stretch.has_value();
    return style.typography.contains(property);
  }) || std::ranges::any_of(editor.session.document().container_animation_tracks(), [&](const auto& track) {
    return track.owner == text.id && track.property.starts_with("text.range.") &&
        text_unranged_property(track.property) == property;
  });
}

inline std::optional<std::pair<std::size_t, std::size_t>> text_edit_format_range(
    const EditorServices& editor, const TextIntent& text, std::string_view property) {
  const auto& edit = editor.session.text_edit();
  const auto* spec = text_typography_property(property);
  if (!spec) return {};
  if (!edit || edit->owner != text.id) {
    if (text_has_local_typography(editor, text, property))
      return std::pair<std::size_t,std::size_t>{0, text.content.size()};
    return {};
  }
  auto start = edit->selection_start(), end = edit->selection_end();
  if (spec->paragraph) return text.content.empty() ? std::nullopt
      : std::optional{text_paragraph_range(text, start, end)};
  if (start == end && property == "text.kerning_adjustment" && start) {
    --start;
    while (start && !utf8_boundary(text.content, start)) --start;
  }
  return std::pair{start, end};
}

inline const AnimationTrack* text_inherited_track(const Document& document,
    const AnimationPropertyAddress& address) {
  const auto* text = document.find_text(address.owner);
  const auto range = text ? text_property_range(*text, address.property) : std::nullopt;
  if (!range) return nullptr;
  const auto property = text_unranged_property(address.property);
  const AnimationTrack* inherited = document.find_container_animation_track(address.owner, property);
  if (inherited && !inherited->enabled) inherited = nullptr;
  for (const auto& track : document.container_animation_tracks()) {
    if (!track.enabled || track.owner != address.owner ||
        text_unranged_property(track.property) != property) continue;
    const auto parent = text_property_range(*text, track.property);
    auto start = range->start;
    if (start == range->end && start) {
      --start;
      while (start && !utf8_boundary(text->content, start)) --start;
    }
    if (parent && parent->start <= start && parent->end >= range->end)
      inherited = &track;
  }
  return inherited;
}

inline TextTypographyValue text_typing_value(const EditorServices& editor, const TextIntent& text,
                                             std::string_view property) {
  const auto& edit = *editor.session.text_edit();
  const auto start = edit.selection_start(), end = edit.selection_end();
  auto value = text_style_typography_value(text, property,
      text_insertion_style(text, start, end, edit.typing));
  const auto* authored = editor.session.document().find_text(text.id);
  if (authored && start == end) {
    const auto address = text_range_property(*authored, start, end, property);
    const auto* track = editor.session.document().find_container_animation_track(text.id, address);
    if (!track) track = text_inherited_track(editor.session.document(), {text.id, address});
    if (track && track->enabled)
      if (const auto sampled = sample_track(*track, editor.timeline.current_frame()))
        std::visit([&](const auto& v) {
          if constexpr (std::is_constructible_v<TextTypographyValue, decltype(v)>) value = v;
        }, *sampled);
  }
  return value;
}

inline std::vector<AnimationPropertyAddress> text_typography_addresses(
    const EditorServices& editor, std::string_view property) {
  std::vector<AnimationPropertyAddress> result;
  for (const auto& owner : editor.properties.animation_property_targets(property)) {
    const auto* text = editor.session.document().find_text(owner);
    if (!text || !text_typography_property(property)) continue;
    const auto range = text_edit_format_range(editor, *text, property);
    if (!range) { result.push_back({owner, std::string(property)}); continue; }
    const bool whole = !editor.session.text_edit() || editor.session.text_edit()->owner != owner ||
        (range->first == 0 && range->second == text->content.size() && range->first < range->second);
    if (whole) {
      // Formatting all characters also establishes the default for future text.
      result.push_back({owner, std::string(property)});
      if (!text_has_local_typography(editor, *text, property)) continue;
    }
    if (range->first == range->second) {
      result.push_back({owner, text_range_property(*text, range->first, range->second, property)});
      continue;
    }
    // Split at existing formatting and animation boundaries so a whole-selection
    // edit reaches nested tracks without flattening heterogeneous manual keys.
    std::vector<std::size_t> cuts{range->first, range->second};
    for (const auto& span : text->spans) {
      if (span.start > range->first && span.start < range->second) cuts.push_back(span.start);
      if (span.end > range->first && span.end < range->second) cuts.push_back(span.end);
    }
    for (const auto& anchor : text->formatting_ranges) {
      if (anchor.start > range->first && anchor.start < range->second) cuts.push_back(anchor.start);
      if (anchor.end > range->first && anchor.end < range->second) cuts.push_back(anchor.end);
    }
    std::ranges::sort(cuts); cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (std::size_t i = 1; i < cuts.size(); ++i)
      result.push_back({owner, text_range_property(*text, cuts[i - 1], cuts[i], property)});
    for (const auto& track : editor.session.document().container_animation_tracks()) {
      if (track.owner != owner || text_unranged_property(track.property) != property) continue;
      const auto pending = text_property_range(*text, track.property);
      if (pending && pending->start == pending->end && pending->start >= range->first && pending->end <= range->second)
        result.push_back({owner, track.property});
    }
  }
  return result;
}
} // namespace vecto::core
