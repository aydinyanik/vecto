// Cryptomatte picking for Mask objects: the canvas picker and the Mask page's matte list
// edit mask.mattes; hovering previews a pick through the evaluator without editing.
#include "vecto/core/mask_commands.hpp"

#include "solved_channel_edits.hpp"

#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

// The evaluated binding of Mask `mask` in the published scene.
const EvaluatedEffect* mask_binding(const EvaluatedScene& scene, const Uuid& mask) {
  const auto find = [&](const auto& styles) -> const EvaluatedEffect* {
    for (const auto& style : styles)
      for (const auto& effect : style.effects)
        if (effect.type == EffectType::mask && effect.effect == mask && effect.mask_scene) return &effect;
    return nullptr;
  };
  for (const auto& item : scene.items)
    if (const auto* found = find(item.style_program.view())) return found;
  for (const auto& scope : scene.paint_scopes)
    if (const auto* found = find(scope.filters)) return found;
  return nullptr;
}

// The Masks whose shared settings `masks` edit: each linked Mask's master, once.
std::vector<Uuid> settings_owners(const Document& document, const std::vector<Uuid>& masks) {
  std::vector<Uuid> owners;
  for (const auto& id : masks)
    if (const auto* mask = document.masks.find(id)) {
      const auto owner = mask_settings_owner(document, *mask).id;
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
    }
  return owners;
}

}  // namespace

std::optional<MaskCommands::CryptomatteLayer> MaskCommands::cryptomatte_layer(const EvaluatedScene& scene,
                                                                             const Uuid& mask) const {
  const auto* binding = mask_binding(scene, mask);
  if (!binding || binding->mask.interpretation != MaskInterpretation::cryptomatte) return std::nullopt;
  const auto offset = inverse(binding->mask_offset);
  for (const auto& item : binding->mask_scene->items) {
    const auto* layer = item.image_pixels ? cryptomatte_image(*item.image_pixels) : nullptr;
    const auto local = inverse(item.world_matrix);
    const auto& rect = item.local_bounds;
    if (!layer || !local || !offset || !(rect.width > 0) || !(rect.height > 0)) continue;
    const auto& data = layer->data();
    const double sx = double(data->width) / rect.width, sy = double(data->height) / rect.height;
    const AffineTransform to_pixel{sx, 0, 0, sy, -rect.x * sx, -rect.y * sy};
    return CryptomatteLayer{data, compose(to_pixel, compose(*local, *offset))};
  }
  return std::nullopt;
}

std::optional<std::string> MaskCommands::cryptomatte_name_at(const EvaluatedScene& scene, const Uuid& mask,
                                                             Point world) const {
  const auto layer = cryptomatte_layer(scene, mask);
  if (!layer) return std::nullopt;
  const auto pixel = transform_point(layer->world_to_pixel, world);
  if (!(pixel.x >= 0) || !(pixel.y >= 0) || pixel.x >= layer->data->width || pixel.y >= layer->data->height)
    return std::nullopt;
  const auto id = layer->data->pick(std::uint32_t(pixel.x), std::uint32_t(pixel.y));
  if (!id) return std::nullopt;
  return layer->data->name_of(*id);
}

std::vector<std::string> MaskCommands::picked_mattes(const Uuid& mask, const std::string& name, MattePick pick) const {
  return picked_mattes(mask, std::vector<std::string>{name}, pick);
}

std::vector<std::string> MaskCommands::picked_mattes(const Uuid& mask, const std::vector<std::string>& names,
                                                     MattePick pick) const {
  // The list as it plays at the current frame: a keyed list edits from its key, not its base.
  const auto& document = editor_.session.evaluated_document();
  const auto* found = document.masks.find(mask);
  if (!found) return {};
  auto mattes = mask_settings_owner(document, *found).mattes;
  if (pick == MattePick::replace) mattes.clear();
  for (const auto& name : names) {
    if (pick == MattePick::remove) std::erase(mattes, name);
    else if (std::ranges::find(mattes, name) == mattes.end()) mattes.push_back(name);
  }
  return mattes;
}

ActionResult MaskCommands::set_mattes(const std::vector<Uuid>& masks, const std::vector<std::string>& mattes) {
  const auto owners = settings_owners(editor_.session_.document, masks);
  if (owners.empty()) return {false, "Select a Mask to set its mattes."};
  return editor_.properties.set_target_properties({{std::string(kMaskObjectMattes), cryptomatte_matte_text(mattes)}},
                                                  owners, "Set Mattes");
}

ActionResult MaskCommands::pick_matte(const std::vector<Uuid>& masks, const std::string& name, MattePick pick) {
  return pick_mattes(masks, std::vector<std::string>{name}, pick);
}

ActionResult MaskCommands::pick_mattes(const std::vector<Uuid>& masks, const std::vector<std::string>& names,
                                       MattePick pick) {
  (void)set_matte_preview({});  // The edit's own evaluation shows the result.
  const auto& document = editor_.session_.document;
  const auto owners = settings_owners(document, masks);
  if (owners.empty() || names.empty() || std::ranges::any_of(names, &std::string::empty))
    return {false, "Pick an object in a Cryptomatte Mask's layer."};
  // Each Mask keeps its own list, so each gets its own value, in one undo step.
  if (editor_.session_.transaction) return {false, "a separate edit transaction is already active"};
  const auto before = editor_.snapshot();
  for (const auto& owner : owners) {
    const auto result = apply_unsolved_edits(editor_,
        {{std::string(kMaskObjectMattes), cryptomatte_matte_text(picked_mattes(owner, names, pick))}}, {owner});
    if (!result.ok) {
      editor_.restore(before);
      return result;
    }
  }
  editor_.evaluate();
  if (editor_.session_.document != before.document)
    editor_.push_history(pick == MattePick::remove ? "Remove Matte" : "Pick Matte", before);
  return {true, {}};
}

bool MaskCommands::preview_matte(const std::vector<Uuid>& masks, const std::optional<std::string>& name, MattePick pick) {
  std::vector<std::pair<Uuid, std::vector<std::string>>> preview;
  if (name)
    for (const auto& mask : masks) preview.emplace_back(mask, picked_mattes(mask, *name, pick));
  if (!set_matte_preview(std::move(preview))) return false;
  // Only the preview changed: evaluate now, or the canvas redraws the previous scene.
  editor_.evaluate();
  return true;
}

bool MaskCommands::set_matte_preview(std::vector<std::pair<Uuid, std::vector<std::string>>> preview) {
  if (preview == matte_preview_) return false;
  const auto& document = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const auto* list : {&matte_preview_, &preview})
    for (const auto& [mask, mattes] : *list) {
      owners.push_back(mask);  // A root Mask has no parent: the Mask itself re-evaluates its scope.
      if (const auto parent = document.parent_of(mask)) owners.push_back(*parent);
    }
  matte_preview_ = preview;
  auto& evaluator = editor_.evaluation_.evaluator();
  evaluator.set_cryptomatte_preview(std::move(preview));
  evaluator.invalidate_owners(owners);
  return true;
}

}  // namespace vecto::core
