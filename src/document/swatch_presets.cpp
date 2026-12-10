// Built-in swatch preset libraries: registry and swatch-only document builder.
#include "vecto/core/swatch_presets.hpp"

#include "swatch_preset_data.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/swatch.hpp"

#include <array>
#include <charconv>
#include <optional>

namespace vecto::core {
namespace {
std::array<std::span<const detail::SwatchPresetTable>, 5> tables() noexcept {
  return {detail::theme_swatch_presets(), detail::print_swatch_presets(), detail::transparent_swatch_presets(),
          detail::gradient_swatch_presets(), detail::game_swatch_presets()};
}

std::optional<Color> parse_value(std::string_view text) {
  if (text.starts_with('#')) return parse_color_hex(text);
  std::array<double, 4> inks{};
  for (auto& ink : inks) {
    int percent{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), percent);
    if (error != std::errc{} || percent < 0 || percent > 100) return std::nullopt;
    ink = percent / 100.0;
    text.remove_prefix(static_cast<std::size_t>(end - text.data()));
    if (!text.empty() && text.front() == '/') text.remove_prefix(1);
  }
  if (!text.empty()) return std::nullopt;
  return cmyk_color(inks[0], inks[1], inks[2], inks[3]);
}

std::vector<Color> parse_values(std::string_view text) {
  std::vector<Color> values;
  while (!text.empty()) {
    const auto space = text.find(' ');
    if (const auto value = parse_value(text.substr(0, space))) values.push_back(*value);
    else return {};
    text = space == std::string_view::npos ? std::string_view{} : text.substr(space + 1);
  }
  return values;
}
}  // namespace

std::vector<SwatchPreset> swatch_presets() {
  std::vector<SwatchPreset> presets;
  for (const auto table : tables())
    for (const auto& preset : table) presets.push_back({preset.name, preset.category});
  return presets;
}

Document build_swatch_preset(std::string_view name) {
  auto document = Document::make_new();
  for (const auto table : tables())
    for (const auto& preset : table) {
      if (preset.name != name) continue;
      const auto group = document.swatches.create_swatch_group(std::string(preset.name));
      const auto type = preset.spot ? SwatchType::spot : SwatchType::global;
      for (const auto& entry : preset.entries) {
        const auto values = parse_values(entry.value);
        if (values.empty()) continue;
        SwatchIntent swatch{{}, std::string(entry.name), type, SwatchKind::color, group, values.front()};
        if (values.size() > 1) {
          swatch.kind = SwatchKind::gradient;
          for (std::size_t i = 0; i < values.size(); ++i)
            swatch.stops.push_back({{}, static_cast<double>(i) / static_cast<double>(values.size() - 1), values[i]});
        }
        if (swatch.name.empty()) swatch.name = std::string(entry.value);
        (void)document.swatches.create_swatch(std::move(swatch));
      }
      return document;
    }
  return document;
}

}  // namespace vecto::core
