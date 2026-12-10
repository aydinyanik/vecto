#pragma once
#include "include/core/SkRefCnt.h"
class SkShader;
namespace vecto::core { struct EvaluatedObjectFieldParameter; struct Rect; }
namespace vecto::renderer::detail {
// An FX parameter driven per pixel by an Object Field (docs/features/object-field.md
// section 7), in the FX raster's pixel space like effect_parameter. `field_bounds` is the
// owner-local rectangle the Field was prepared for.
[[nodiscard]] sk_sp<SkShader> object_field_parameter_shader(const core::EvaluatedObjectFieldParameter& parameter,
    core::Rect field_bounds, core::Rect bounds, double scale, double multiplier);
}  // namespace vecto::renderer::detail
