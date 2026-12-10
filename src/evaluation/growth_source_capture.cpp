// A Growth Field source as it renders: the source's own branch, captured on its own at the
// solve's frame. No pixels are read back; the renderer replays this scene when it builds the map.
#include "vecto/core/document.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace vecto::core {
namespace {

bool reads_field(const EffectEntry& effect, const Uuid& field) {
  return std::ranges::any_of(effect_field_layers(effect), [&](const FieldAssignment& layer) {
    return layer.kind == FieldLayerKind::source && layer.field_id == field;
  });
}

// Where a stack stops contributing to the solve: at the first FX that reads the Field, because
// that FX and those after it need the solve's result. Pre-FX stops the source's stack at once.
std::optional<std::size_t> stack_cut(const StyleDefinitionIntent& definition, const Uuid& field, bool whole_stack) {
  if (whole_stack) return 0;
  const auto reader = std::ranges::find_if(definition.effects, [&](const EffectEntry& effect) { return reads_field(effect, field); });
  if (reader == definition.effects.end()) return std::nullopt;
  return static_cast<std::size_t>(reader - definition.effects.begin());
}

template <class Styles>
void restore_definitions(Styles& styles, const std::unordered_map<std::string, Uuid>& originals) {
  for (auto& style : styles) {
    const auto found = originals.find(style.definition.text());
    if (found == originals.end()) continue;
    style.definition = found->second;
    for (auto& entry : style.entries) entry.definition = found->second;
  }
}

}  // namespace

std::shared_ptr<const EvaluatedScene> RectangleEvaluator::rendered_field_source(const Document& document,
    const RenderedSourceRequest& request, std::string& error) const {
  if (std::ranges::find(solving_fields_, request.field) != solving_fields_.end()) {
    error = "source depends on this Field";
    return {};
  }
  Document sampled = document;
  // Like Masks and Image Fields, a hidden source still counts.
  for (auto cursor = document.parent_of(request.source); cursor; cursor = document.parent_of(*cursor))
    if (auto* object = sampled.mutable_object_of(*cursor)) object->visibility = Visibility::on;

  // Each cut stack is an isolated copy, since other wearers of a shared Style are unaffected.
  // Its copy's id is put back on the captured scene, so that recapturing an unchanged source
  // compares equal and keeps the solved map.
  std::unordered_map<std::string, Uuid> originals;
  const auto cut_stacks = [&](const Uuid& owner) {
    auto* appearance = sampled.appearance.mutable_appearance_of(owner);
    if (!appearance) return;
    bool stopped = false;
    std::erase_if(appearance->style_tags, [&](const Uuid& id) {
      if (stopped) return true;
      auto* tag = sampled.mutable_find<StyleTagIntent>(id);
      const auto* definition = tag ? sampled.appearance.find_style_definition(tag->definition) : nullptr;
      if (!definition) return false;
      const auto cut = stack_cut(*definition, request.field, request.pre_fx && owner == request.source);
      if (!cut) return false;
      auto isolated = *definition;
      // Keep scratch identities stable across recaptures; the UUID table is append-only.
      isolated.id = Uuid{definition->id.text() + "/growth-source/" + id.text()};
      isolated.effects.erase(isolated.effects.begin() + static_cast<std::ptrdiff_t>(*cut), isolated.effects.end());
      originals.emplace(isolated.id.text(), definition->id);
      tag->definition = isolated.id;
      sampled.style_definitions_.push_back(std::move(isolated));
      stopped = true;
      return false;
    });
  };
  std::vector<Uuid> pending{request.source};
  while (!pending.empty()) {
    const auto owner = std::move(pending.back());
    pending.pop_back();
    cut_stacks(owner);
    if (const auto* children = document.children_of(owner)) pending.insert(pending.end(), children->begin(), children->end());
  }

  auto scene = capture_reference_scene(std::move(sampled), request.source, {}, request.frame, error, &request.field);
  if (!scene) return {};
  // Only the source's own artwork counts as coverage, never its artboard's background.
  scene->artboard_color = {0, 0, 0, 0};
  for (auto& artboard : scene->artboards) artboard.color = {0, 0, 0, 0};
  for (auto& item : scene->items) {
    restore_definitions(item.style_program, originals);
    for (auto& entry : item.appearance_program)
      if (const auto found = originals.find(entry.definition.text()); found != originals.end()) entry.definition = found->second;
  }
  for (auto& scope : scene->paint_scopes) restore_definitions(scope.filters, originals);
  return std::make_shared<const EvaluatedScene>(std::move(*scene));
}

}  // namespace vecto::core
