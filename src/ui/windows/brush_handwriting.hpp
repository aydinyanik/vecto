#pragma once
#include "vecto/core/canonical_path.hpp"

namespace vecto::ui::windows {
// One connected pen trajectory in a 400 x 100 preview-design coordinate space.
// Centerline handwriting, rather than a font outline or baked brush geometry.
core::CanonicalPath brush_handwriting_path();
}  // namespace vecto::ui::windows
