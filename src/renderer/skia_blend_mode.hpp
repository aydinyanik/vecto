#pragma once

#include "vecto/core/blend_mode.hpp"

#include "include/core/SkRefCnt.h"

class SkBlender;
class SkPaint;

namespace vecto::renderer::detail {

[[nodiscard]] sk_sp<SkBlender> blend_mode_blender(core::BlendMode mode);
void apply_blend_mode(SkPaint& paint, core::BlendMode mode);
// Blends an FX result onto its own input: both share the layer's coverage, so
// a filter (Crosshatch paper, colour changes) never adds coverage where the
// input is partly transparent.
[[nodiscard]] sk_sp<SkBlender> same_layer_blend_mode_blender(core::BlendMode mode);

}  // namespace vecto::renderer::detail
