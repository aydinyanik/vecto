#include "vecto/core/text_effector.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

const std::vector<TextEffectorProperty>& text_effector_properties() {
  static const auto properties = [] {
    std::vector<TextEffectorProperty> result;
    const auto add = [&](std::string id, std::string label, std::string section,
                         TextEffectorValue initial, double low = 0, double high = 1,
                         double step = .01, std::vector<std::string> choices = {}) {
      result.push_back({"effector.text." + id, std::move(label), std::move(section),
                        std::move(initial), low, high, step, std::move(choices), {}});
    };
    for (const auto& p : text_typography_properties()) {
      const bool mode = p.id == "text.capitalization" || p.id == "text.caps" || p.id == "text.script";
      if ((!p.choices.empty() && !mode) ||
          (p.group == TextTypographyGroup::advanced && p.id != kTextFontStretch)) continue;
      add("enable." + std::string(p.id), std::string(p.label), "Properties", false);
      add("output." + std::string(p.id), std::string(p.label), "Properties", std::visit([](const auto& v) -> TextEffectorValue { return v; }, p.initial),
          p.minimum, p.maximum, p.step);
      auto& spec = result.back(); spec.typography = p.id;
      for (auto choices = p.choices; !choices.empty();) {
        const auto split = choices.find('|');
        spec.choices.emplace_back(choices.substr(0, split));
        if (split == std::string_view::npos) break;
        choices.remove_prefix(split + 1);
      }
    }
    const auto output = [&](std::string id, std::string label, TextEffectorValue initial, double low = 0, double high = 1, double step = .01) {
      add("enable." + id, label, "Properties", false);
      add("output." + id, label, "Properties", std::move(initial), low, high, step);
      result.back().typography = std::move(id);
    };
    output("fill.color", "Fill Color", Color{76, 141, 255, 255});
    output("stroke.color", "Stroke Color", Color{0, 0, 0, 255});
    output("stroke.width", "Stroke Width", 0.0, 0, 10000, .1);
    output(std::string(kTextFrameWidth), "Frame Width", 300.0, .01, 1000000, 1);
    output(std::string(kTextFrameHeight), "Frame Height", 200.0, .01, 1000000, 1);
    output(std::string(kTextPathStart), "Path Start", 0.0);
    output(std::string(kTextPathEnd), "Path End", 1.0);
    output(std::string(kTextPathNormalOffset), "Path Offset", 0.0, -1000000, 1000000, .1);
    add("content.mode", "Replacement", "Character Content", std::string("off"), 0, 1, 1,
        {"off", "specified", "random"});
    add("content.pattern", "Characters", "Character Content", std::string("*"));
    add("content.randomize", "Randomize Specified Characters", "Character Content", false);
    add("content.pool", "Random Pool", "Character Content", std::string("alphanumeric"), 0, 1, 1,
        {"letters", "numbers", "alphanumeric", "symbols", "custom"});
    add("content.custom", "Custom Pool", "Character Content", std::string("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"));
    add("content.amount", "Amount", "Character Content", 1.0);
    add("content.seed", "Seed", "Character Content", 0.0, 0, 2147483647, 1);
    add("content.rate", "Changes / Second", "Character Content", 0.0, 0, 1000, .1);
    add("content.phase", "Phase", "Character Content", 0.0, -1000000, 1000000, .1);
    add("reveal.enabled", "Reveal", "Reveal", false);
    add("reveal.progress", "Progress", "Reveal", 0.0);
    add("reveal.unresolved", "Unrevealed", "Reveal", std::string("hidden"), 0, 1, 1,
        {"hidden", "replacement"});
    add("caret.enabled", "Caret", "Caret", false);
    add("caret.custom_color", "Custom Color", "Caret", false);
    add("caret.color", "Color", "Caret", Color{255, 255, 255, 255});
    add("caret.blink", "Blink", "Caret", true);
    add("caret.period", "Blink Period", "Caret", 1.0, .01, 60, .05);
    add("caret.duty", "Visible Fraction", "Caret", .5);
    add("caret.phase", "Blink Phase", "Caret", 0.0, -1000000, 1000000, .05);
    add("caret.hide_complete", "Hide When Complete", "Caret", true);
    add("caret.position_mode", "Position", "Caret", std::string("frontier"), 0, 1, 1,
        {"frontier", "explicit"});
    add("caret.position", "Source Character", "Caret", 0.0, 0, 1000000, 1);
    add("caret.shape", "Shape", "Caret", std::string("bar"), 0, 1, 1,
        {"bar", "underline", "block"});
    add("caret.size", "Size", "Caret", 1.0, .01, 100, .05);
    add("caret.width", "Width", "Caret", .05, .001, 10, .01);
    add("caret.offset_x", "Offset X", "Caret", 0.0, -10000, 10000, .1);
    add("caret.offset_y", "Offset Y", "Caret", 0.0, -10000, 10000, .1);
    add("layout.replacement", "Replacement Layout", "Layout", std::string("slots"), 0, 1, 1,
        {"slots", "reflow"});
    add("layout.lines", "Line Response", "Layout", std::string("independent"), 0, 1, 1,
        {"independent", "push", "fixed-height"});
    return result;
  }();
  return properties;
}

const TextEffectorProperty* text_effector_property(std::string_view id) {
  const auto& properties = text_effector_properties();
  const auto found = std::ranges::find(properties, id, &TextEffectorProperty::id);
  return found == properties.end() ? nullptr : &*found;
}

std::optional<TextEffectorValue> text_effector_value(const EffectorIntent& value, std::string_view id) {
  if (value.kind != EffectorKind::text) return {};
  const auto* spec = text_effector_property(id);
  if (!spec) return {};
  const auto found = value.text_outputs.find(id);
  return found == value.text_outputs.end() ? spec->initial : found->second;
}

bool valid_text_effector_value(std::string_view id, const TextEffectorValue& value) {
  const auto* spec = text_effector_property(id);
  if (!spec || spec->initial.index() != value.index()) return false;
  if (text_typography_property(spec->typography)) return std::visit([&](const auto& v) {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, Color>) return false;
    else return valid_text_typography_value(spec->typography, v);
  }, value);
  if (const auto* color = std::get_if<Color>(&value)) return valid_color(*color);
  if (const auto* n = std::get_if<double>(&value))
    return std::isfinite(*n) && *n >= spec->minimum && *n <= spec->maximum &&
        ((id != "effector.text.content.seed" && id != "effector.text.caret.position") || std::floor(*n) == *n);
  if (const auto* s = std::get_if<std::string>(&value))
    return s->size() <= 65536 && valid_utf8(*s) &&
        (spec->choices.empty() || std::ranges::find(spec->choices, *s) != spec->choices.end());
  return true;
}

bool valid_text_effector(const EffectorIntent& value) {
  if (value.text_selections.size() > 256) return false;
  for (const auto& ref : value.text_selections)
    if (!valid_selection_set_ref(ref) || !ref.key.starts_with("characters/")) return false;
  for (const auto& [id, v] : value.text_outputs) if (!valid_text_effector_value(id, v)) return false;
  return true;
}

bool text_effector_selected(const TextIntent& text, const EffectorIntent& effector,
                             std::size_t start, std::size_t end) {
  if (effector.text_selections.empty()) return true;
  return text_selection_contains(text, effector.text_selections, start, end);
}

bool text_selection_contains(const TextIntent& text, std::span<const SelectionSetRef> references,
                             std::size_t start, std::size_t end) {
  for (auto cursor = start; cursor < end;) {
    auto next = cursor;
    for (const auto& ref : references) if (ref.owner == text.id)
      for (const auto& set : text.character_selections) if (ref.key == "characters/" + set.id)
        for (const auto& range : set.ranges)
          if (range.start <= cursor && range.end > cursor) next = std::max(next, range.end);
    if (next == cursor) return false;
    cursor = next;
  }
  return start < end;
}

double text_effector_number(const EffectorIntent& e, std::string_view id) {
  const auto v = text_effector_value(e, "effector.text." + std::string(id));
  return v && std::holds_alternative<double>(*v) ? std::get<double>(*v) : 0;
}
bool text_effector_switch(const EffectorIntent& e, std::string_view id) {
  const auto v = text_effector_value(e, "effector.text." + std::string(id));
  return v && std::holds_alternative<bool>(*v) && std::get<bool>(*v);
}
std::string text_effector_mode(const EffectorIntent& e, std::string_view id) {
  const auto v = text_effector_value(e, "effector.text." + std::string(id));
  return v && std::holds_alternative<std::string>(*v) ? std::get<std::string>(*v) : std::string{};
}

} // namespace vecto::core
