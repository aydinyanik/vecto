#include "vecto/application/native_asset_kind.hpp"
#include "vecto/application/native_asset.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/modifier_menu_catalog.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace vecto::application {
namespace {
bool generator(core::GenerateModifierKind kind) {
  const auto key = "modifier.generate." + std::string(core::generate_modifier_kind_name(kind));
  const auto index = core::modifier_menu_entry_index(key);
  if (index == core::kModifierMenuEntries.size()) return false;
  const auto* group = core::modifier_menu_group(core::kModifierMenuEntries[index].group);
  return group && group->section == core::ModifierMenuSection::generators;
}
}  // namespace

std::string native_asset_preset_category(const NativeAsset& asset) {
  // FX, generator, modifier, graph. Source artwork is deliberately neutral.
  std::array<bool, 4> kinds{};
  std::vector<core::Uuid> pending;
  for (const auto& root : asset.info.roots)
    if (std::ranges::find(asset.info.dependencies, root) == asset.info.dependencies.end())
      pending.push_back(root);
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    const auto& document = asset.document;
    if (const auto* appearance = document.appearance.appearance_of(id))
      kinds[0] = kinds[0] || !appearance->style_tags.empty();
    if (const auto* object = document.object_of(id))
      kinds[3] = kinds[3] || !object->node_graphs.empty();
    if (const auto* modifier = document.find_generate_modifier(id))
      kinds[generator(modifier->kind) ? 1 : 2] = true;
    else if (document.find_bend(id)) kinds[2] = true;
    else if (document.find_boolean(id) || document.find_blend(id) || document.find_point_generator(id) ||
             document.find_point_cloud(id)) kinds[1] = true;
    if (const auto* group = document.find_group(id)) {
      kinds[0] = kinds[0] || group->filter_layer.has_value();
      kinds[1] = kinds[1] || group->pattern.has_value() || group->live_paint.has_value() || group->particles_3d.has_value();
      kinds[2] = kinds[2] || group->layout.has_value();
    }
    if (const auto* children = document.children_of(id))
      pending.insert(pending.end(), children->begin(), children->end());
  }
  const auto count = std::ranges::count(kinds, true);
  if (count > 1) return "Setup Presets/Mixed";
  constexpr std::array names{"Setup Presets/FX", "Setup Presets/Generator", "Setup Presets/Modifier", "Setup Presets/Node Graph"};
  for (std::size_t i = 0; i < kinds.size(); ++i)
    if (kinds[i]) return names[i];
  return asset.info.inputs.empty() && asset.info.controls.empty() ? std::string{} : "Setup Presets/Mixed";
}

std::vector<std::string> native_asset_categories(const NativeAsset& asset, std::vector<std::string> categories) {
  for (const auto& category : categories) {
    auto folded = category;
    std::ranges::transform(folded, folded.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (folded.starts_with("setup presets/")) return categories;
  }
  if (auto category = native_asset_preset_category(asset); !category.empty()) categories.push_back(std::move(category));
  return categories;
}
}  // namespace vecto::application
