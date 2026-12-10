#pragma once
// Focus Blur depth Image resolution (DOF-R1). An explicit Depth Source wins; Auto
// picks an Image showing a depth pass, preferring the one closest to the FX owner
// in the hierarchy (a Render Passes group keeps its depth pass beside the beauty).

#include "vecto/core/document_value_types.hpp"

#include <optional>

namespace vecto::core {

class Document;
struct FieldIntent;

[[nodiscard]] std::optional<Uuid> resolve_focus_blur_depth_source(const Document&, const std::optional<Uuid>& authored,
                                                                  const std::optional<Uuid>& owner);
// The Depth (AI) Field the FX reads instead: an explicit Depth Source, or for Auto when no Image
// shows a depth pass, the Field whose source is closest to the FX owner. Null otherwise.
[[nodiscard]] const FieldIntent* focus_blur_depth_ai_field(const Document&, const std::optional<Uuid>& authored,
                                                           const std::optional<Uuid>& owner);

// True when an enabled Focus Blur FX reads this Image as its depth, so a hidden
// render pass must still be decoded.
[[nodiscard]] bool focus_blur_reads_depth_image(const Document&, const Uuid& image);

}  // namespace vecto::core
