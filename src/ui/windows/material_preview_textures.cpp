#include "material_preview_textures.hpp"

#include "vecto/core/evaluator.hpp"

#ifdef VECTO_GLTF_CANVAS
#include "path_tracer_artwork.hpp"
#include "renderer/gltf/canvas_service.hpp"
#include "renderer/linux/solid_vulkan_interop.hpp"
#endif

#include <algorithm>
#include <vector>

namespace vecto::ui::windows {

struct MaterialPreviewTextures::State final {
#ifdef VECTO_GLTF_CANVAS
  // Device textures only: no host copies, so the readiness callback never runs.
  PathTracerArtwork artwork{[] {}};
  std::vector<solid::SolidMaterialArtwork> shown;
#endif
  // The inputs of the shown textures: an unchanged frame skips the per-item comparison.
  std::vector<std::pair<std::string, std::shared_ptr<const core::EvaluatedScene>>> channels;
  std::vector<core::ShaderTextureBinding> textures;
  core::Uuid owner;
  bool ready{true};
  std::string error;
};

MaterialPreviewTextures::MaterialPreviewTextures() : state_(std::make_unique<State>()) {}

MaterialPreviewTextures::~MaterialPreviewTextures() = default;

bool MaterialPreviewTextures::ready() const noexcept { return state_->ready; }

const std::string& MaterialPreviewTextures::error() const noexcept { return state_->error; }

bool MaterialPreviewTextures::update(const core::EvaluatedScene& scene,
                                     const std::vector<core::ShaderTextureBinding>& textures, const core::Uuid& owner) {
  auto& s = *state_;
  if (s.ready && s.owner == owner && s.textures == textures && s.channels == scene.material_channels) return false;
  s.channels = scene.material_channels;
  s.textures = textures;
  s.owner = owner;
  s.ready = true;
  s.error.clear();
#ifdef VECTO_GLTF_CANVAS
  const auto device = renderer::linux_platform::shared_device_uuid();
  std::vector<solid::SolidMaterialArtwork> next;
  for (const auto& texture : textures) {
    const auto* binding = &texture.binding;
    if (binding->material_object.empty() || binding->artboard.empty()) continue;
    const core::Uuid key{binding->artboard};
    if (std::ranges::find(next, key, &solid::SolidMaterialArtwork::owner) != next.end()) continue;
    const auto found = std::ranges::find(scene.material_channels, binding->artboard,
                                         [](const auto& entry) -> const std::string& { return entry.first; });
    if (found == scene.material_channels.end() || !found->second) {
      // Until the evaluator publishes the capture, the slot keeps its factor.
      s.ready = false;
      continue;
    }
    // The capture covers its Material's artboard: one plane of all its items, as the 3D Layer
    // path draws it for a mesh linking the Material (PathTracerArtwork::material_textures).
    const auto& capture = *found->second;
    solid::SolidGather source;
    source.artboard = key;
    for (std::size_t item = 0; item < capture.items.size(); ++item) source.artwork_items.push_back(item);
    const auto planes = s.artwork.planes(scene, source, {}, device, false, {}, binding, &capture);
    s.ready = s.ready && s.artwork.ready();
    if (!s.artwork.error().empty()) s.error = s.artwork.error();
    if (!planes.empty()) next.push_back({key, planes.front().texture});
  }
  if (next == s.shown) return false;
  s.shown = std::move(next);
  renderer::gltf::set_canvas_frame_artwork(owner, s.shown);
  return true;
#else
  (void)scene;
  (void)textures;
  s.error = "Live Material textures need the glTF canvas renderer";
  return false;
#endif
}

void MaterialPreviewTextures::clear(const core::Uuid& owner) {
  auto& s = *state_;
#ifdef VECTO_GLTF_CANVAS
  s.artwork.clear();
  s.shown.clear();
  renderer::gltf::set_canvas_frame_artwork(owner, {});
#else
  (void)owner;
#endif
  s.channels.clear();
  s.textures.clear();
  s.owner = {};
  s.ready = true;
  s.error.clear();
}

}  // namespace vecto::ui::windows
