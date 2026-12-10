#pragma once

#include "vecto/core/document_intents.hpp"

namespace vecto::core {

class Document;

// Geometry-owned local reference frame, before transforms or appearance. It can
// describe a stable design frame (for example a swept circle) rather than the
// current visible fragment. Layout consumes this rectangle without shape rules.
[[nodiscard]] Rect primitive_reference_frame(const PrimitiveIntent& primitive);

// Whether the primitive can consume evaluated width/height without fitting its
// generated path. Keep this alongside its reference-frame contract.
[[nodiscard]] bool primitive_supports_frame_resize(PrimitiveKind kind) noexcept;

// A Background authors no size: it takes its owning artboard's width and height
// whenever it is evaluated, so artboard resizes never touch its intent. Other
// primitives, and Backgrounds outside an artboard, are returned unchanged.
[[nodiscard]] PrimitiveIntent artboard_sized_primitive(const Document& document, const PrimitiveIntent& primitive);

} // namespace vecto::core
