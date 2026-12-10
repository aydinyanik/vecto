#include "layer_3d_export_edits.hpp"

#include "vecto/core/action_result.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/layer_3d_intent.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace vecto::core {
namespace {
// The stored value an edit asks for: absolute, or (numbers) added to or multiplied with it.
std::optional<Layer3DExportValue> edited_value(const PropertyEdit& edit, const Layer3DExportValue& current) {
  if (const auto* number = std::get_if<double>(&edit.value)) {
    const auto* stored = std::get_if<double>(&current);
    if (!stored) return std::nullopt;
    switch (edit.mode) {
      case PropertyEditMode::absolute: return *number;
      case PropertyEditMode::add: return *stored + *number;
      case PropertyEditMode::multiply: return *stored * *number;
    }
    return std::nullopt;
  }
  if (edit.mode != PropertyEditMode::absolute) return std::nullopt;
  if (const auto* flag = std::get_if<bool>(&edit.value)) return *flag;
  if (const auto* text = std::get_if<std::string>(&edit.value)) return *text;
  return std::nullopt;
}
}  // namespace

bool layer_3d_export_edits(const std::vector<PropertyEdit>& edits) noexcept {
  return !edits.empty() && std::ranges::all_of(edits, [](const PropertyEdit& edit) {
    return layer_3d_export_property(edit.id);
  });
}

ActionResult apply_layer_3d_export_edits(EditorCore& editor, const std::vector<PropertyEdit>& edits,
                                         const std::vector<Uuid>& targets,
                                         const std::vector<std::vector<Uuid>>* per_edit_targets) {
  if (per_edit_targets && per_edit_targets->size() != edits.size())
    return {false, "Mismatched property edit targets"};
  auto& document = editor.session_.document;
  Document candidate = document;
  std::vector<Uuid> owners;
  for (std::size_t index = 0; index < edits.size(); ++index) {
    const auto& edit = edits[index];
    if (!find_layer_3d_export_field(edit.id)) return {false, "unknown property identifier: " + edit.id};
    const auto eligible = editor.eligible_targets(edit.id, per_edit_targets ? (*per_edit_targets)[index] : targets);
    if (eligible.empty()) return {false, "Select a 3D Layer to edit " + edit.id};
    for (const auto& owner : eligible) {
      if (candidate.effective_lock(owner, LockScope::full_branch)) return {false, "The 3D Layer is locked"};
      auto settings = *candidate.layers_3d.find(owner);
      const auto current = layer_3d_export_value(settings.export_settings, edit.id);
      const auto value = current ? edited_value(edit, *current) : std::nullopt;
      if (!value) return {false, "Invalid value for " + edit.id};
      if (auto refusal = set_layer_3d_export_value(settings.export_settings, edit.id, *value); !refusal.empty())
        return {false, std::move(refusal)};
      if (!candidate.layers_3d.set(std::move(settings))) return {false, "Export setting edit failed: " + edit.id};
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
    }
  }
  if (candidate == document) return {true, {}};
  // Export settings change no rendering.
  publish_component_edit(document, std::move(candidate), owners, false);
  editor.evaluate();
  return {true, {}};
}
}  // namespace vecto::core
