// SWATCH-003 SVG export of global color swatches as CSS custom properties. The
// root carries `--name: value` declarations plus `data-vecto-swatches` (property,
// swatch name and exact authored value) so Vecto import can restore the swatches;
// linked solid paints reference the property with their resolved value as fallback.
#include "svg_export_internal.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace vecto::application {
namespace {
std::string hex(core::Color color) {
  const auto c = core::color_in_space(color, core::ColorSpace::srgb);
  char buffer[8];
  std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", core::sdr_byte(c.red), core::sdr_byte(c.green),
                core::sdr_byte(c.blue));
  return buffer;
}

std::string css_value(core::Color color) {
  auto wide = svg_detail::wide_css(color);
  return wide.empty() ? hex(color) : wide;
}

std::string percent_encoded(std::string_view text) {
  std::string result;
  for (const unsigned char c : text) {
    if (std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.' || c == '(' || c == ')' || c == ',' ||
        c == '#' || c == '/' || c == '+' || c == ':' || c >= 0x80) {
      result += static_cast<char>(c);
    } else {
      char buffer[4];
      std::snprintf(buffer, sizeof(buffer), "%%%02X", c);
      result += buffer;
    }
  }
  return result;
}

std::string property_slug(std::string_view name) {
  std::string slug;
  for (const unsigned char c : name) {
    if (std::isalnum(c)) slug += static_cast<char>(std::tolower(c));
    else if (!slug.empty() && slug.back() != '-') slug += '-';
  }
  while (!slug.empty() && slug.back() == '-') slug.pop_back();
  if (slug.empty() || std::isdigit(static_cast<unsigned char>(slug.front()))) slug = "swatch-" + slug;
  if (slug.back() == '-') slug.pop_back();
  return slug;
}
}  // namespace

std::vector<SvgSwatchVariable> svg_swatch_variables(const core::Document& document, double frame) {
  std::vector<SvgSwatchVariable> variables;
  constexpr std::string_view prefix = "appearance.entry.", suffix = ".color";
  for (const auto& swatch : document.swatches.swatches().swatches) {
    if (swatch.kind != core::SwatchKind::color || swatch.type == core::SwatchType::plain) continue;
    SvgSwatchVariable variable{property_slug(swatch.name), swatch.name,
        core::sampled_swatch_color(document, swatch.id, frame).value_or(swatch.color), {}};
    const auto base = variable.property;
    for (std::size_t counter = 2; std::ranges::any_of(variables, [&](const auto& other) {
           return other.property == variable.property;
         }); ++counter)
      variable.property = base + "-" + std::to_string(counter);
    for (const auto& link : document.swatches.swatches().links) {
      const auto& property = link.target.property;
      if (link.swatch != swatch.id || !property.starts_with(prefix) || !property.ends_with(suffix)) continue;
      variable.entries.push_back(core::Uuid{property.substr(prefix.size(), property.size() - prefix.size() - suffix.size())});
    }
    variables.push_back(std::move(variable));
  }
  return variables;
}

namespace svg_detail {
std::string Writer::swatch_root() const {
  if (settings.swatch_variables.empty()) return {};
  std::string style, data;
  for (const auto& variable : settings.swatch_variables) {
    style += "--" + variable.property + ":" + css_value(variable.value) + ";";
    if (!data.empty()) data += ';';
    data += percent_encoded(variable.property) + "|" + percent_encoded(variable.swatch) + "|" +
        percent_encoded(core::color_serialized(variable.value));
  }
  return " style=\"" + style + "\" data-vecto-swatches=\"" + data + "\"";
}

std::string Writer::swatch_reference(const EvaluatedAppearanceEntry& entry, Color color) const {
  const auto found = swatch_entries.find(entry.entry.text());
  if (found == swatch_entries.end()) return {};
  const auto& variable = settings.swatch_variables[found->second];
  // Only where the evaluated paint still is the swatch value (not effector-modified).
  if (rgb(color) != rgb(variable.value)) return {};
  return "var(--" + variable.property + ", " + css_value(variable.value) + ")";
}
}  // namespace svg_detail
}  // namespace vecto::application
