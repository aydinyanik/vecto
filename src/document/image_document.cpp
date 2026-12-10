#include "vecto/core/document.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/mask_family.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/raster_family.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/focus_blur_depth_source.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/node_graph_native.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
bool valid_image_pass_name(std::string_view name) noexcept {
  return !name.empty() && name.size() <= 255 &&
      std::ranges::none_of(name, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}
bool valid_image(const ImageIntent& image) noexcept {
  // Keep authored sound intent dormant when a video is relinked to a silent source.
  return is_uuid_v7(image.asset.text()) && !image.locator.empty() &&
      image.locator.size() <= 32768 && image.digest.size() == 64 &&
      std::ranges::all_of(image.digest, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      }) && image.input_space >= ImageInputSpace::automatic &&
      image.input_space <= ImageInputSpace::linear_srgb && image.alpha >= ImageAlpha::automatic &&
      image.alpha <= ImageAlpha::ignore && image.layer <= 65535 &&
      (image.pass.empty() || valid_image_pass_name(image.pass)) && (image.pass.empty() || !image.layer) &&
      is_finite(image.width) && is_finite(image.height) &&
      image.width > 0 && image.height > 0 && image.width <= 1e9 && image.height <= 1e9 &&
      (!image.gltf || (!image.video && valid_gltf_intent(*image.gltf))) &&
      (!image.splat || (!image.video && !image.gltf && valid_splat_intent(*image.splat))) &&
      (!image.video || (is_finite(image.video->duration_seconds) && image.video->duration_seconds > 0 &&
        is_finite(image.video->frames_per_second) && image.video->frames_per_second > 0 &&
        image.video->frames_per_second <= 240 && is_finite(image.video->start_seconds) &&
        std::abs(image.video->start_seconds) <= 1000000 && is_finite(image.video->source_in) &&
        is_finite(image.video->source_out) && image.video->source_in >= 0 && image.video->source_out >= 0 &&
        image.video->source_in < video_source_out(*image.video) && video_source_out(*image.video) <= image.video->duration_seconds &&
        (image.video->take_id.empty() || (is_uuid_v7(image.video->take_id) && image.video->input_digest.size() == 64)) &&
        valid_video_retime(image.video->retime) &&
        (!image.video->has_audio || image.video->editorial.has_value()) &&
        (!image.video->editorial || valid_editorial(*image.video->editorial))));
}
const ImageIntent* RasterFamily::find_image(const Uuid& id) const noexcept {
  return doc().indexed(doc().images_, id);
}
Uuid RasterFamily::create_image(const HierarchyTarget& target, ImageIntent image) {
  const auto* board = doc().find_artboard(target.artboard);
  if (!board || !valid_image(image) || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && doc().effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  image.id = make_uuid_v7(); image.parent.reset(); image.children.clear();
  const auto id = image.id;
  doc().append(doc().images_, std::move(image));
  if (!doc().attach(id, target)) { doc().pop_back(doc().images_); return {}; }
  doc().append(doc().appearances_, {id, {}, {}});
  if (!doc().finite()) { doc().detach(id); doc().pop_back(doc().appearances_); doc().pop_back(doc().images_); return {}; }
  doc().mark_changed({id}, true);
  return id;
}
bool RasterFamily::replace_image(const Uuid& id, ImageIntent image) {
  auto* value = doc().mutable_find<ImageIntent>(id);
  if (!value || image.id != id || image.parent != value->parent ||
      image.children != value->children || !valid_image(image)) return false;
  auto previous = *value;
  *value = std::move(image);
  if (!doc().finite()) { *value = std::move(previous); return false; }
  doc().mark_changed({id}, false);
  return true;
}
bool RasterFamily::replace_image_with_paint_layer(const Uuid& id, PaintLayerIntent layer) {
  const auto* image = find_image(id);
  if (!image || layer.id != id || layer.parent != image->parent || layer.children != image->children ||
      !valid_paint_layer(layer)) return false;
  Document candidate = doc();
  candidate.erase_where(candidate.images_, [&](const auto& value) { return value.id == id; });
  candidate.append(candidate.paint_layers_, std::move(layer));
  std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == id && !animatable_property_type(candidate, id, track.property);
  });
  std::vector<Uuid> affected{id};
  for (auto parent = candidate.parent_of(id); parent; parent = candidate.parent_of(*parent)) affected.push_back(*parent);
  candidate.mark_changed(std::move(affected), true);
  if (!candidate.finite()) return false;
  doc() = std::move(candidate);
  return true;
}

const std::vector<ImageIntent>& RasterFamily::images() const noexcept { return doc().images_; }

bool image_pass_deferred(const Document& document, const ImageIntent& image) {
  if (image.pass.empty() || document.effective_visibility(image.id)) return false;
  for (auto node = std::optional{image.id}; node; node = document.parent_of(*node))
    if (std::ranges::any_of(document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
          return track.owner == *node && track.property == kNodeVisibility; })) return false;
  if (std::ranges::any_of(document.fields(), [&](const FieldIntent& field) {
        return field.image_reference == image.id;
      })) return false;
  const auto image_property = [](std::string_view property) {
    if (!property.ends_with(kFieldImageReference)) return false;
    const auto prefix = property.size() - kFieldImageReference.size();
    return prefix == 0 || property[prefix - 1] == '.';
  };
  const auto graph_reads_image = [&](const NodeGraphTag& graph) {
    for (const auto& node : graph.nodes) {
      if (node.kind != PropertyGraphNodeKind::field &&
          node.kind != PropertyGraphNodeKind::field_list) continue;
      const auto schema = graph_native_type(node);
      if (!schema) continue;
      for (std::size_t i = 0; i < node.native_values.size() && i < schema->properties.size(); ++i) {
        if (!image_property(schema->properties[i].id)) continue;
        const auto* reference = std::get_if<std::string>(&node.native_values[i]);
        if (reference && *reference == image.id.text()) return true;
      }
    }
    return false;
  };
  for (const auto& owner : graph_objects(document)) {
    if (std::ranges::any_of(document.object_of(owner)->node_graphs, graph_reads_image)) return false;
  }
  if (std::ranges::any_of(document.node_groups(), graph_reads_image)) return false;
  for (const auto& track : document.composed_read_animation_tracks()) {
    const bool field_reference = track.property == kFieldImageReference && document.find_field(track.owner);
    const bool graph_reference = track.property.starts_with(kNodeGraphPrefix) && image_property(track.property) &&
        graph_parameter_base(document, track.owner, track.property).has_value();
    if (!field_reference && !graph_reference) continue;
    for (const auto& key : track.keys) {
      const auto* reference = std::get_if<std::string>(&key.value);
      if (reference && *reference == image.id.text()) return false;
    }
  }
  if (focus_blur_reads_depth_image(document, image.id)) return false;
  return std::ranges::none_of(document.masks.all(), [&](const MaskObjectIntent& mask) { return mask.source == image.id; });
}

const std::vector<PaintLayerIntent>& RasterFamily::paint_layers() const noexcept { return doc().paint_layers_; }

} // namespace vecto::core
