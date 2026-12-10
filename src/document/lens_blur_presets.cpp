#include "vecto/core/lens_blur_presets.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>

namespace vecto::core {
Uuid create_lens_blur_preset(Document& document, const Uuid& board_id, std::size_t preset) {
  const auto* board = document.find_artboard(board_id);
  if (!board || preset >= lens_blur_preset_names.size()) return {};
  auto candidate = document;
  const auto name = std::string(lens_blur_preset_names[preset]);
  const auto root = candidate.create_group({board_id, {}, board->children.size()},
      {.position = {board->width * .5, board->height * .5}}, "Aperture - " + name);
  if (root.text().empty()) return {};
  const HierarchyTarget target{board_id, root, 0};
  Uuid shape;
  if (preset == 2) {
    shape = candidate.create_rectangle(target);
    if (shape.text().empty()) return {};
    auto value = *candidate.find_primitive(shape);
    value.width = value.height = 224.; value.name = name;
    if (!candidate.replace_primitive(shape, value)) return {};
  } else {
    constexpr std::array<PrimitiveKind, 12> kinds{
        PrimitiveKind::circle, PrimitiveKind::polygon, PrimitiveKind::circle,
        PrimitiveKind::polygon, PrimitiveKind::polygon, PrimitiveKind::polygon,
        PrimitiveKind::donut, PrimitiveKind::star, PrimitiveKind::star,
        PrimitiveKind::star, PrimitiveKind::heart, PrimitiveKind::cross};
    shape = candidate.create_primitive(kinds[preset], target);
    if (shape.text().empty()) return {};
    const auto original = *candidate.find_primitive(shape);
    auto value = original; value.name = name;
    if (preset == 1) value.point_count = 3;
    if (preset >= 3 && preset <= 5) value.point_count = preset == 3 ? 5 : preset == 4 ? 6 : 8;
    if (preset >= 7 && preset <= 9) value.point_count = static_cast<int>(preset) - 4;
    if (value != original && !candidate.replace_primitive(shape, value)) return {};
  }
  const AppearanceTarget appearance{AppearanceOwnerKind::base, shape};
  const auto entries = candidate.appearance.appearance_of(shape)->base_entries;
  bool filled = false;
  for (auto entry : entries) {
    if (entry.kind == AppearanceEntryKind::fill && !filled) {
      const auto original = entry;
      entry.color = {255,255,255,255}; entry.opacity = 1.; entry.enabled = true;
      if (entry != original && !candidate.appearance.apply_appearance_entry(shape, entry)) return {};
      filled = true;
    } else if (!candidate.appearance.delete_appearance_entry(appearance, entry.id)) return {};
  }
  if (!filled) {
    const auto fill = candidate.appearance.add_appearance_entry(appearance, AppearanceEntryKind::fill);
    AppearanceProperties white; white.color = Color{255,255,255,255};
    if (fill.text().empty() || !candidate.appearance.set_appearance_properties({{appearance, fill}}, white)) return {};
  }
  const auto aberration = candidate.effects.add_effect(shape, EffectType::chromatic_aberration);
  if (aberration.text().empty()) return {};
  for (const auto& style : candidate.appearance.style_definitions())
    if (std::ranges::find(style.effects, aberration, &EffectEntry::id) != style.effects.end()) {
      EffectProperties settings;
      settings.chromatic_aberration_distance = 9.; settings.chromatic_aberration_angle = 24.;
      if (!candidate.effects.set_effect_properties({{style.id, aberration}}, settings)) return {};
      break;
    }
  if (!candidate.set_visibility({root}, Visibility::off) || !candidate.finite()) return {};
  document = std::move(candidate);
  return root;
}
} // namespace vecto::core
