#include "vecto/core/automation_text.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/text_commands.hpp"

#include <algorithm>
#include <unordered_map>

// API-013: code-point indices, the installed font faces and a side-effect free describe of Text
// (docs/slices/API-013-text.md). Edits are in automation_text_edits.cpp.
namespace vecto::core {
namespace {
bool lead(char byte) { return (static_cast<unsigned char>(byte) & 0xC0U) != 0x80U; }
}  // namespace

std::optional<std::size_t> text_code_point_offset(std::string_view utf8, std::size_t index) noexcept {
  std::size_t seen{};
  for (std::size_t offset = 0; offset < utf8.size(); ++offset) {
    if (!lead(utf8[offset])) continue;
    if (seen == index) return offset;
    ++seen;
  }
  return seen == index ? std::optional{utf8.size()} : std::nullopt;
}

std::size_t text_code_point_index(std::string_view utf8, std::size_t offset) noexcept {
  const auto end = std::min(offset, utf8.size());
  return static_cast<std::size_t>(std::count_if(utf8.begin(), utf8.begin() + static_cast<std::ptrdiff_t>(end), lead));
}

TextFontsResult AutomationCommands::text_fonts(std::string_view query, std::size_t offset, std::size_t limit) const {
  auto found = editor_.text.search_fonts(query);
  TextFontsResult result{found.status, std::move(found.message), {}, found.faces.size()};
  if (offset < found.faces.size()) {
    const auto count = std::min(limit, found.faces.size() - offset);
    const auto first = found.faces.begin() + static_cast<std::ptrdiff_t>(offset);
    result.faces.assign(first, first + static_cast<std::ptrdiff_t>(count));
  }
  return result;
}

TextDescribeResult AutomationCommands::describe_text(std::span<const std::string> targets) const {
  TextDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kTextTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<const TextIntent*> texts;
  for (const auto& name : targets) {
    const auto found = nodes.find(name);
    const auto* text = found == nodes.end() ? nullptr : document.find_text(found->second);
    if (found == nodes.end()) result.refused.push_back({name, {}, "not_found"});
    else if (!text) result.refused.push_back({name, {}, "not_applicable"});
    else if (std::ranges::find(texts, text) != texts.end()) result.refused.push_back({name, {}, "duplicate"});
    else texts.push_back(text);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown or non-Text targets; nothing was described"};
    return result;
  }
  for (const auto* text : texts) {
    const std::string_view content = text->content;
    TextDescription item;
    item.id = text->id;
    item.kind = text->path_binding ? "artistic" : text->layout_mode == TextLayoutMode::area ? "area" : "point";
    auto shown = std::min(content.size(), kTextDescribedBytes);
    while (shown && !utf8_boundary(content, shown)) --shown;
    item.content = std::string(content.substr(0, shown));
    item.content_truncated = shown < content.size();
    item.length = text_code_point_index(content, content.size());
    item.bytes = content.size();
    item.font = text->font;
    item.size = text->size;
    item.tracking = text->tracking;
    item.leading = text->leading;
    item.alignment = text->alignment;
    item.frame_width = text->frame_width;
    item.frame_height = text->frame_height;
    item.path = text->path_binding;
    if (text->path_binding)
      if (const auto* path = document.find_path(text->path_binding->path); path && text->path_binding->contour < path->contours.size())
        item.contour = path->contours[text->path_binding->contour].id;
    item.typography = text->typography;
    item.span_count = text->spans.size();
    for (const auto& span : text->spans) {
      if (item.spans.size() == kTextDescribedSpans) break;
      item.spans.push_back({text_code_point_index(content, span.start), text_code_point_index(content, span.end), span.style});
    }
    for (const auto& range : text->formatting_ranges) {
      if (item.ranges.size() == kTextDescribedSpans) break;
      item.ranges.push_back({range.id, text_code_point_index(content, range.start), text_code_point_index(content, range.end)});
    }
    for (const auto& track : document.container_animation_tracks()) {
      if (item.tracks.size() == kTextDescribedSpans) break;
      if (track.owner == text->id && track.property.starts_with("text."))
        item.tracks.push_back({track.property, track.enabled, track.keys.size()});
    }
    result.targets.push_back(std::move(item));
  }
  return result;
}

}  // namespace vecto::core
