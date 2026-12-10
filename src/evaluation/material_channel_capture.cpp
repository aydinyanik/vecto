#include "material_channel_capture.hpp"

#include "vecto/core/channel_shuffle.hpp"
#include "vecto/core/gltf_frame.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

// Appends `scene`'s items to `items` (and its paint scopes to `scopes`, renumbered), each
// passed through a Channel Shuffle with `settings`, inside an Add composite when `add`.
void append_shuffled(std::vector<DrawItem>& items, std::vector<EvaluatedPaintScope>& scopes,
                     const EvaluatedScene& scene, const Uuid& material, std::string_view role,
                     const ChannelShuffleSettings& settings, bool add) {
  const auto offset = items.size();
  const auto id = [&](std::string_view part) {
    return Uuid{material.text() + "/packed-" + std::string(role) + std::string(part)};
  };
  for (const auto& source : scene.items) {
    auto item = source;
    EvaluatedEffect shuffle;
    shuffle.type = EffectType::channel_shuffle;
    shuffle.channel_shuffle = settings;
    shuffle.effect = id("-shuffle");
    shuffle.tag = id("-style");
    shuffle.definition = id("-style");
    EvaluatedStyleProgram style;
    style.tag = shuffle.tag;
    style.definition = shuffle.definition;
    style.effects.push_back(std::move(shuffle));
    auto programs = item.style_program.view();
    programs.push_back(std::move(style));
    item.style_program = std::move(programs);
    if (add) {
      ObjectCompositeScope scope;
      scope.object = id("-composite");
      scope.blend_mode = BlendMode::add;
      item.composite_scopes.insert(item.composite_scopes.begin(), std::move(scope));
    }
    update_appearance_visual_bounds(item);
    items.push_back(std::move(item));
  }
  for (auto scope : scene.paint_scopes) {
    scope.begin += offset;
    scope.end += offset;
    scopes.push_back(std::move(scope));
  }
}

}  // namespace

std::vector<MaterialChannelRequest> material_channel_requests(const EvaluatedScene& scene) {
  std::vector<MaterialChannelRequest> result;
  // A Material graph's Canvas Texture slots (shader-graph.md 5.5).
  const auto append = [&](const ResolvedSurfaceMaterial& resolved) {
    append_material_channel_requests(result, resolved.program_textures);
  };
  std::vector<const GltfFrame*> seen;
  for (const auto& item : scene.items) {
    // A 3D primitive's Material tag requests its channels as a glTF slot's does.
    if (item.surface_material) append(*item.surface_material);
    const auto* frame = item.image_pixels ? dynamic_cast<const GltfFrame*>(item.image_pixels->external.get()) : nullptr;
    if (!frame || std::ranges::find(seen, frame) != seen.end()) continue;
    seen.push_back(frame);
    for (const auto& node : frame->surface_materials)
      for (const auto& assignment : node) append(assignment);
  }
  return result;
}

std::shared_ptr<const EvaluatedScene> pack_material_channels(const Uuid& material,
                                                             const std::shared_ptr<const EvaluatedScene>& metallic,
                                                             const std::shared_ptr<const EvaluatedScene>& roughness) {
  const auto& base = roughness ? roughness : metallic;
  if (!base) return nullptr;
  auto packed = std::make_shared<EvaluatedScene>(*base);
  std::vector<DrawItem> items;
  std::vector<EvaluatedPaintScope> scopes;
  // Green roughness, blue metallic (the glTF packing); red stays 0. The two images are
  // added, so each channel keeps exactly the value drawn into it.
  ChannelShuffleSettings settings;
  settings.operation = ChannelShuffleOperation::copy;
  settings.red_source = ChannelShuffleSource::zero;
  settings.alpha_source = ChannelShuffleSource::unchanged;
  if (roughness) {
    settings.green_source = ChannelShuffleSource::red;
    settings.blue_source = metallic ? ChannelShuffleSource::zero : ChannelShuffleSource::one;
    append_shuffled(items, scopes, *roughness, material, "roughness", settings, false);
  }
  if (metallic) {
    settings.green_source = roughness ? ChannelShuffleSource::zero : ChannelShuffleSource::one;
    settings.blue_source = ChannelShuffleSource::red;
    append_shuffled(items, scopes, *metallic, material, "metallic", settings, roughness != nullptr);
  }
  packed->items = std::move(items);
  packed->paint_scopes = std::move(scopes);
  return packed;
}

}  // namespace vecto::core
