#include "vecto/core/document.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/color_exposure.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <new>

namespace vecto::core {
namespace {

bool continuation(unsigned char value) noexcept { return (value & 0xc0U) == 0x80U; }

std::size_t shifted(std::size_t value, std::ptrdiff_t delta) noexcept {
  return delta < 0 ? value - std::min(value, static_cast<std::size_t>(-delta))
                   : value + static_cast<std::size_t>(delta);
}

TextStyleOverride minimized(TextStyleOverride style, const TextIntent& base) {
  if (style.font) {
    if (style.font->family == base.font.family) style.font->family.reset();
    if (style.font->style == base.font.style) style.font->style.reset();
    if (style.font->weight == base.font.weight) style.font->weight.reset();
    if (style.font->stretch == base.font.stretch) style.font->stretch.reset();
    if (style.font->empty()) style.font.reset();
  }
  if (style.size == base.size) style.size.reset();
  return style;
}

void merge_text_style(TextStyleOverride& merged, const TextStyleOverride& style) {
  if (style.font) {
    if (!merged.font) merged.font.emplace();
    if (style.font->family) merged.font->family = style.font->family;
    if (style.font->style) merged.font->style = style.font->style;
    if (style.font->weight) merged.font->weight = style.font->weight;
    if (style.font->stretch) merged.font->stretch = style.font->stretch;
  }
  if (style.size) merged.size = style.size;
  for (const auto& [id, member] : style.typography) merged.typography.insert_or_assign(id, member);
  if (style.color) merged.color = style.color;
  if (style.glyph_transform) merged.glyph_transform = style.glyph_transform;
}

}  // namespace

bool TextStyleOverride::empty() const noexcept {
  return !font && !size && !color && !glyph_transform && typography.empty();
}

bool valid_utf8(std::string_view value) noexcept {
  for (std::size_t index = 0; index < value.size();) {
    const auto lead = static_cast<unsigned char>(value[index]);
    std::size_t length{};
    std::uint32_t code{};
    if (lead <= 0x7fU) { length = 1; code = lead; }
    else if (lead >= 0xc2U && lead <= 0xdfU) { length = 2; code = lead & 0x1fU; }
    else if (lead >= 0xe0U && lead <= 0xefU) { length = 3; code = lead & 0x0fU; }
    else if (lead >= 0xf0U && lead <= 0xf4U) { length = 4; code = lead & 0x07U; }
    else return false;
    if (index + length > value.size()) return false;
    for (std::size_t offset = 1; offset < length; ++offset) {
      const auto next = static_cast<unsigned char>(value[index + offset]);
      if (!continuation(next)) return false;
      code = (code << 6U) | (next & 0x3fU);
    }
    if ((length == 2 && code < 0x80U) || (length == 3 && code < 0x800U) ||
        (length == 4 && code < 0x10000U) || code > 0x10ffffU ||
        (code >= 0xd800U && code <= 0xdfffU)) return false;
    index += length;
  }
  return true;
}

bool utf8_boundary(std::string_view value, std::size_t offset) noexcept {
  return offset <= value.size() && (offset == value.size() ||
      !continuation(static_cast<unsigned char>(value[offset])));
}

std::vector<TextSpan> normalize_text_spans(std::vector<TextSpan> spans,
                                           const TextIntent& base) {
  for (auto& span : spans) span.style = minimized(std::move(span.style), base);
  std::erase_if(spans, [&](const TextSpan& span) {
    return span.start >= span.end || span.end > base.content.size() ||
           !utf8_boundary(base.content, span.start) ||
           !utf8_boundary(base.content, span.end) || span.style.empty();
  });
  std::ranges::sort(spans, {}, [](const TextSpan& span) {
    return std::pair{span.start, span.end};
  });
  std::vector<TextSpan> output;
  output.reserve(spans.size());
  for (auto span : spans) {
    if (!output.empty() && span.start < output.back().end) span.start = output.back().end;
    if (span.start >= span.end) continue;
    if (!output.empty() && output.back().end == span.start &&
        output.back().style == span.style) {
      output.back().end = span.end;
    } else output.push_back(std::move(span));
  }
  return output;
}

bool valid_text_intent(const TextIntent& value) noexcept try {
  if (value.linked_fonts.size() > 256) return false;
  std::size_t font_bytes{};
  for (std::size_t i = 0; i < value.linked_fonts.size(); ++i) {
    const auto& link = value.linked_fonts[i];
    if (link.family.empty() || link.resolved_family.empty() || link.locator.empty() || link.locator.size() > 32768 ||
        link.digest.size() != 64 || link.style.empty() || !valid_utf8(link.style) || !valid_utf8(link.family) || !valid_utf8(link.resolved_family)) return false;
    for (std::size_t j = 0; j < i; ++j) if (value.linked_fonts[j].family == link.family && value.linked_fonts[j].style == link.style) return false;
    bool shared{};
    for (std::size_t j = 0; j < i; ++j) shared = shared || (link.resource && value.linked_fonts[j].resource == link.resource);
    if (link.resource && !shared) font_bytes += link.resource->bytes.size();
    if (font_bytes > 128ULL * 1024 * 1024) return false;
  }
  if (!valid_utf8(value.content) || value.font.family.empty() || value.font.style.empty() ||
      !is_finite(value.font.weight) || value.font.weight < 1 || value.font.weight > 1000 || value.font.stretch == 0 ||
      !is_finite(value.size) || value.size < 0.0 || !is_finite(value.tracking) ||
      !is_finite(value.leading) || value.leading < 0.0 ||
      !is_finite(value.frame_width) || !is_finite(value.frame_height) ||
      value.frame_width < 0.0 || value.frame_height < 0.0 ||
      (value.layout_mode == TextLayoutMode::area &&
       (value.frame_width <= 0.0 || value.frame_height <= 0.0)) ||
      (value.path_binding &&
       (value.path_binding->path.text().empty() ||
        !is_finite(value.path_binding->start) ||
        !is_finite(value.path_binding->end) ||
        !is_finite(value.path_binding->normal_offset) ||
        value.path_binding->start < 0.0 || value.path_binding->start > 1.0 ||
        value.path_binding->end < 0.0 || value.path_binding->end > 1.0 ||
        std::abs(value.path_binding->start - value.path_binding->end) <=
            1.0e-9)) ||
      value.effectors.size() > 16 ||
      !std::ranges::all_of(value.effectors, [](const EffectorAssignment& assignment) {
        return !assignment.effector_id.text().empty() &&
            is_finite(assignment.strength) && !assignment.selection_id &&
            !assignment.weight_map_id &&
            assignment.member_anchor <= GeneratedMemberAnchor::baseline &&
            static_cast<unsigned>(assignment.text_grouping) <=
                static_cast<unsigned>(TextEffectorGrouping::line);
      })) return false;
  for (const auto& [id, member] : value.typography)
    if (!valid_text_typography_value(id, member)) return false;
  if (value.character_selections.size() > 256) return false;
  for (std::size_t i = 0; i < value.character_selections.size(); ++i) {
    const auto& set = value.character_selections[i];
    if (!is_uuid_v7(set.id) || set.name.empty() || !valid_utf8(set.name) || set.ranges.size() > 65536) return false;
    for (std::size_t j = 0; j < i; ++j) if (value.character_selections[j].id == set.id) return false;
    for (const auto& r : set.ranges)
      if (r.start > r.end || r.end > value.content.size() ||
          !utf8_boundary(value.content, r.start) || !utf8_boundary(value.content, r.end)) return false;
  }
  for (const auto& range : value.formatting_ranges)
    if (range.start > range.end || range.end > value.content.size() ||
        !utf8_boundary(value.content, range.start) || !utf8_boundary(value.content, range.end) ||
        !text_property_range(value, "text.range." + range.id + ".size")) return false;
  std::size_t previous{};
  for (const auto& span : value.spans) {
    if (span.start >= span.end || span.start < previous || span.end > value.content.size() ||
        !utf8_boundary(value.content, span.start) || !utf8_boundary(value.content, span.end) ||
        span.style.empty()) return false;
    if (span.style.size && (!is_finite(*span.style.size) || *span.style.size < 0.0)) return false;
    if (span.style.font) {
      const auto font = span.style.font->resolve(value.font);
      if (font.family.empty() || font.style.empty() || !is_finite(font.weight) ||
          font.weight < 1 || font.weight > 1000 || font.stretch == 0) return false;
    }
    for (const auto& [id, member] : span.style.typography)
      if (!valid_text_typography_value(id, member)) return false;
    if (span.style.glyph_transform && !std::ranges::all_of(
        *span.style.glyph_transform, [](double component) { return is_finite(component); })) return false;
    previous = span.end;
  }
  return true;
} catch (const std::bad_alloc&) {
  // Validation could not finish; preserve the nonthrowing refusal contract.
  return false;
}

TextStyleOverride text_insertion_style(const TextIntent& text, std::size_t start,
                                       std::size_t end, const TextStyleOverride& typing) {
  auto byte = start;
  if (start == end && byte) {
    --byte;
    while (byte && !utf8_boundary(text.content, byte)) --byte;
  }
  TextStyleOverride result;
  for (const auto& span : text.spans)
    if (span.start <= byte && byte < span.end) { result = span.style; break; }
  merge_text_style(result, typing);
  return result;
}

bool replace_text_range(TextIntent& value, std::size_t start, std::size_t end,
                        std::string_view replacement, TextStyleOverride typing) {
  if (start > end || end > value.content.size() || !utf8_boundary(value.content, start) ||
      !utf8_boundary(value.content, end) || !valid_utf8(replacement)) return false;
  typing = text_insertion_style(value, start, end, typing);
  const auto delta = static_cast<std::ptrdiff_t>(replacement.size()) -
                     static_cast<std::ptrdiff_t>(end - start);
  std::vector<TextSpan> next;
  for (auto span : value.spans) {
    if (span.end <= start) next.push_back(std::move(span));
    else if (span.start >= end) {
      span.start = shifted(span.start, delta); span.end = shifted(span.end, delta);
      next.push_back(std::move(span));
    } else {
      if (span.start < start) next.push_back({span.start, start, span.style});
      if (span.end > end) next.push_back(
          {start + replacement.size(), shifted(span.end, delta), std::move(span.style)});
    }
  }
  const auto move_anchor = [&](auto& range) {
    const auto move = [&](std::size_t p, bool trailing) {
      if (p < start || (p == start && !trailing)) return p;
      if (p > end) return shifted(p, delta);
      return start + (trailing ? replacement.size() : 0);
    };
    range.start = move(range.start, false); range.end = move(range.end, true);
  };
  for (auto& range : value.formatting_ranges) {
    // New characters follow selection-start/caret affinity, including animated
    // formatting. A following run must not take over the inserted text.
    const bool follows = range.start > start ||
        (start == end && start && range.start == start && range.end > start);
    move_anchor(range);
    if (follows && range.start < start + replacement.size()) range.start = start + replacement.size();
  }
  for (auto& set : value.character_selections) for (auto& range : set.ranges) move_anchor(range);
  value.content.replace(start, end - start, replacement);
  typing = minimized(std::move(typing), value);
  if (!replacement.empty() && !typing.empty()) {
    next.push_back({start, start + replacement.size(), std::move(typing)});
  }
  value.spans = normalize_text_spans(std::move(next), value);
  return valid_text_intent(value);
}

bool edit_text_content(TextIntent& value, std::string_view content) {
  if (!valid_utf8(content)) return false;
  const std::string_view current = value.content;
  if (current == content) return true;
  // Replace only the changed middle, on code point boundaries, so the unchanged
  // start and end keep their styles and formatting ranges.
  std::size_t prefix = 0;
  const auto shortest = std::min(current.size(), content.size());
  while (prefix < shortest && current[prefix] == content[prefix]) ++prefix;
  while (prefix > 0 && !utf8_boundary(current, prefix)) --prefix;
  std::size_t suffix = 0;
  while (suffix < shortest - prefix &&
         current[current.size() - 1 - suffix] == content[content.size() - 1 - suffix]) {
    ++suffix;
  }
  while (suffix > 0 && !utf8_boundary(current, current.size() - suffix)) --suffix;
  const auto replacement = content.substr(prefix, content.size() - prefix - suffix);
  return replace_text_range(value, prefix, current.size() - suffix, replacement);
}

bool apply_text_style(TextIntent& value, std::size_t start, std::size_t end,
                      TextStyleOverride style) {
  if (start >= end || end > value.content.size() ||
      !utf8_boundary(value.content, start) || !utf8_boundary(value.content, end)) return false;
  std::vector<std::size_t> boundaries{0, value.content.size(), start, end};
  for (const auto& span : value.spans) {
    boundaries.push_back(span.start);
    boundaries.push_back(span.end);
  }
  std::ranges::sort(boundaries);
  boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
  std::vector<TextSpan> result;
  for (std::size_t index = 1; index < boundaries.size(); ++index) {
    const auto segment_start = boundaries[index - 1];
    const auto segment_end = boundaries[index];
    if (segment_start == segment_end) continue;
    TextStyleOverride merged;
    const auto existing = std::ranges::find_if(value.spans, [&](const TextSpan& span) {
      return span.start <= segment_start && segment_start < span.end;
    });
    if (existing != value.spans.end()) merged = existing->style;
    if (segment_start >= start && segment_end <= end) {
      merge_text_style(merged, style);
    }
    if (!merged.empty()) result.push_back({segment_start, segment_end, std::move(merged)});
  }
  value.spans = normalize_text_spans(std::move(result), value);
  return valid_text_intent(value);
}

std::string_view text_alignment_name(TextAlignment value) noexcept {
  switch (value) {
    case TextAlignment::start: return "start";
    case TextAlignment::center: return "center";
    case TextAlignment::end: return "end";
  }
  return "start";
}

std::optional<TextAlignment> parse_text_alignment(std::string_view value) noexcept {
  if (value == "start") return TextAlignment::start;
  if (value == "center") return TextAlignment::center;
  if (value == "end") return TextAlignment::end;
  return std::nullopt;
}

std::string_view text_layout_mode_name(TextLayoutMode value) noexcept {
  return value == TextLayoutMode::area ? "area" : "point";
}

std::optional<TextLayoutMode> parse_text_layout_mode(std::string_view value) noexcept {
  if (value == "point") return TextLayoutMode::point;
  if (value == "area") return TextLayoutMode::area;
  return std::nullopt;
}

#include "text_typography.inc"
}  // namespace vecto::core
