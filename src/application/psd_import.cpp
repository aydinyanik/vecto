#include "vecto/application/psd_import.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/image_io/psd_layers.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::application {
namespace {
using core::BlendMode;
// Photoshop blend keys; Dissolve has no Vecto counterpart.
std::optional<BlendMode> blend_mode(const std::array<char, 4>& key) {
  constexpr std::pair<std::string_view, BlendMode> modes[]{
      {"norm", BlendMode::normal}, {"dark", BlendMode::darken}, {"mul ", BlendMode::multiply},
      {"idiv", BlendMode::color_burn}, {"lbrn", BlendMode::linear_burn}, {"dkCl", BlendMode::darker_color},
      {"lite", BlendMode::lighten}, {"scrn", BlendMode::screen}, {"div ", BlendMode::color_dodge},
      {"lddg", BlendMode::add}, {"lgCl", BlendMode::lighter_color}, {"over", BlendMode::overlay},
      {"sLit", BlendMode::soft_light}, {"hLit", BlendMode::hard_light}, {"vLit", BlendMode::vivid_light},
      {"lLit", BlendMode::linear_light}, {"pLit", BlendMode::pin_light}, {"hMix", BlendMode::hard_mix},
      {"diff", BlendMode::difference}, {"smud", BlendMode::exclusion}, {"fsub", BlendMode::subtract},
      {"fdiv", BlendMode::divide}, {"hue ", BlendMode::hue}, {"sat ", BlendMode::saturation},
      {"colr", BlendMode::color}, {"lum ", BlendMode::luminosity}, {"pass", BlendMode::pass_through}};
  const std::string_view name(key.data(), key.size());
  for (const auto& [psd, mode] : modes) if (psd == name) return mode;
  return std::nullopt;
}
core::ImageIntent layer_image(const std::shared_ptr<const core::ImageOriginal>& source, const std::string& locator,
                              std::uint32_t layer, double width, double height) {
  core::ImageIntent image;
  image.locator = locator;
  image.original = source;
  image.layer = layer;
  image.width = width; image.height = height;
  return image;
}
SvgImportNode image_node(core::ImageIntent image, std::string name, double x, double y) {
  SvgImportNode node;
  node.kind = SvgImportNode::Kind::image;
  node.name = std::move(name);
  // Images are centered on their position; the content root is the canvas top-left.
  node.transform.position = {x + image.width * .5, y + image.height * .5};
  node.image = std::move(image);
  return node;
}
}  // namespace

PsdImport decode_psd(std::shared_ptr<const core::ImageOriginal> source, const std::string& locator,
                     const std::string& name) {
  if (!source) throw std::runtime_error("Missing Photoshop source");
  const auto document = source->on_disk()
      ? image_io::read_psd_layers(std::filesystem::path(std::u8string(locator.begin(), locator.end())))
      : image_io::read_psd_layers(source->bytes);
  if (!document.width || !document.height) throw std::runtime_error("Photoshop document has no canvas");
  PsdImport result;
  result.artwork.name = name;
  result.artwork.width = document.width; result.artwork.height = document.height;
  result.artwork.root.name = "Layers";
  // Layers decode from RGB and grayscale documents; other modes keep the composite.
  const bool layered = document.color_mode == 1 || document.color_mode == 3;
  std::vector<SvgImportNode> open{std::move(result.artwork.root)};
  const auto blend = [&](const image_io::PsdLayer& layer, bool group) {
    const auto mode = blend_mode(layer.blend);
    if (!mode) ++result.unmapped_blends;
    return mode && (group || *mode != BlendMode::pass_through) ? *mode : BlendMode::normal;
  };
  std::uint32_t images{};
  for (const auto& layer : layered ? std::span(document.layers) : std::span<const image_io::PsdLayer>{}) {
    if (layer.section == image_io::PsdSection::group_end) {
      open.emplace_back();
      continue;
    }
    if (layer.section != image_io::PsdSection::layer) {
      if (open.size() < 2) continue;  // A folder record without its divider.
      auto folder = std::move(open.back()); open.pop_back();
      folder.name = layer.name;
      folder.blend = blend(layer, true);
      folder.opacity = layer.opacity / 255.0;
      folder.visibility = layer.hidden ? core::Visibility::off : core::Visibility::inherit;
      if (layer.masked) ++result.masks;
      open.back().children.push_back(std::move(folder));
      continue;
    }
    if (layer.adjustment || !layer.color_channels || !layer.width || !layer.height) {
      ++result.skipped_layers;
      continue;
    }
    auto node = image_node(layer_image(source, locator, layer.subimage, layer.width, layer.height),
                           layer.name.empty() ? "Layer " + std::to_string(layer.subimage) : layer.name,
                           layer.left, layer.top);
    node.blend = blend(layer, false);
    // Fill opacity equals layer opacity for raster content without layer effects.
    node.opacity = layer.opacity / 255.0 * (layer.fill_opacity / 255.0);
    node.visibility = layer.hidden ? core::Visibility::off : core::Visibility::inherit;
    if (layer.masked) ++result.masks;
    if (layer.clipped) ++result.clipped;
    if (layer.effects) ++result.effects;
    open.back().children.push_back(std::move(node));
    ++images;
  }
  while (open.size() > 1) {  // Unterminated folders close at the top of the stack.
    auto folder = std::move(open.back()); open.pop_back();
    if (folder.name.empty()) folder.name = "Group";
    open.back().children.push_back(std::move(folder));
  }
  result.artwork.root = std::move(open.front());
  if (!images) {
    result.flattened = true;
    result.artwork.root.children.clear();
    result.artwork.root.children.push_back(
        image_node(layer_image(source, locator, 0, document.width, document.height), name, 0, 0));
  }
  return result;
}

}  // namespace vecto::application
