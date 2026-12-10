#include "vecto/core/action_result.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/focus_blur.hpp"
#include "vecto/core/focus_blur_depth_source.hpp"
#include "../evaluation/depth_ai_focus.hpp"
#include "vecto/core/scan_registration.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace vecto::core {
namespace {

const EffectEntry* focus_blur_entry(const Document& document, const EffectSelection& selection) {
  const auto* entries = document.effects.effect_entries(selection.definition, selection.effect);
  if (!entries) {
    return nullptr;
  }
  const auto found = std::ranges::find(*entries, selection.effect, &EffectEntry::id);
  return found != entries->end() && found->type == EffectType::focus_blur ? &*found : nullptr;
}

}  // namespace

std::optional<double> EffectCommands::focus_blur_depth_at(const EffectSelection& selection, Point point) const {
  const auto& document = editor_.session_.document;
  const auto* effect = focus_blur_entry(document, selection);
  if (!effect) {
    return std::nullopt;
  }
  const auto owners = document.appearance.style_owners(selection.definition);
  const auto owner = owners.empty() ? std::optional<Uuid>{} : std::optional<Uuid>{owners.front()};
  const auto* depth_field = focus_blur_depth_ai_field(document, effect->focus_blur_source, owner);
  auto source = resolve_focus_blur_depth_source(document, effect->focus_blur_source, owner);
  if (depth_field) source = depth_field->image_reference;
  const auto* image = source ? document.raster.find_image(*source) : nullptr;
  const auto world = image ? document.world_matrix(image->id) : std::nullopt;
  const auto to_image = world ? inverse(*world) : std::nullopt;
  if (!to_image) {
    return std::nullopt;
  }
  const auto pixels = depth_field
      ? depth_ai_focus_sample(document, *depth_field, editor_.timeline_.current_frame,
                              [this](const ImageIntent& still) { return editor_.evaluation_.image_pixels(still); }, false).pixels
      : rgba_pixels(editor_.evaluation_.image_pixels(*image));
  if (!pixels || !pixels->width || !pixels->height || pixels->half_rgba.empty()) {
    return std::nullopt;
  }
  // Lens breathing scales the shown frame about the depth image's centre; an affine
  // map keeps that a uniform scale about the mapped centre, so undo it in document space.
  const auto& frame = editor_.evaluation_.frame().sampled;
  const Document& shown = frame && frame->id() == document.id() ? *frame : document;
  const auto* sampled = focus_blur_entry(shown, selection);
  const double breathing = focus_blur_breathing_scale(sampled ? sampled->focus_blur : effect->focus_blur);
  if (breathing != 1.0) {
    const auto centre = transform_point(*world, {0.0, 0.0});
    point = {centre.x + (point.x - centre.x) / breathing, centre.y + (point.y - centre.y) / breathing};
  }
  const auto local = transform_point(*to_image, point);
  const auto at = scan_local_to_pixel(local, image->width, image->height, pixels->width, pixels->height);
  const double x = std::floor(at.x);
  const double y = std::floor(at.y);
  if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 ||
      x >= static_cast<double>(pixels->width) || y >= static_cast<double>(pixels->height)) {
    return std::nullopt;
  }
  const auto sample = half_to_float_pixel(pixels->half_rgba[static_cast<std::size_t>(y) * pixels->width + static_cast<std::size_t>(x)]);
  // Decoded pixels are premultiplied by coverage; depth is the red channel.
  if (!(sample[3] > 0.5F)) {
    return std::nullopt;
  }
  const double depth = static_cast<double>(sample[0]) / static_cast<double>(sample[3]);
  return std::isfinite(depth) && depth > 0 ? std::optional<double>{depth} : std::nullopt;
}

ActionResult EffectCommands::focus_blur_focus_at(const std::vector<EffectSelection>& effects, Point point) {
  if (effects.empty()) {
    return {false, "Select a Depth of Field FX"};
  }
  for (const auto& effect : effects) {
    if (!focus_blur_entry(editor_.session_.document, effect)) {
      return {false, "The focus pipette applies to Depth of Field FX only"};
    }
  }
  const auto depth = focus_blur_depth_at(effects.front(), point);
  if (!depth) {
    return {false, "No depth under this point"};
  }
  const auto& limits = kFocusBlurParameters[0];
  EffectProperties properties;
  properties.focus_blur.emplace().focus_distance = std::clamp(*depth, limits.minimum, limits.maximum);
  return set_effect_properties(effects, properties, "Set Focus Distance");
}

}  // namespace vecto::core
