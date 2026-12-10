#pragma once

#include "vecto/core/appearance.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_value_types.hpp"

#include <optional>

namespace vecto::core {
class Document;
enum class PrimitiveKind : std::uint8_t;

// Arc, Line, Spiral, Fractal Curve, Grid and Pattern Grid are open: their
// stroke draws them, and their bounds include its width and cap.
[[nodiscard]] bool open_primitive(PrimitiveKind kind) noexcept;

// An object's base paint as single-paint consumers read it (item colors,
// open-primitive strokes, Blend and Boolean sources): the first fill and the
// first stroke of its base appearance. The appearance stack is the only paint
// source; nothing mirrors it into the object's own intent.
[[nodiscard]] const AppearanceEntry* base_fill_entry(const Document&, const Uuid& owner) noexcept;
[[nodiscard]] const AppearanceEntry* base_stroke_entry(const Document&, const Uuid& owner) noexcept;
// The same entries for editing; null when the stack has none of that kind.
[[nodiscard]] AppearanceEntry* mutable_base_fill_entry(Document&, const Uuid& owner);
[[nodiscard]] AppearanceEntry* mutable_base_stroke_entry(Document&, const Uuid& owner);
// Sets the first base fill's or stroke's properties as an ordinary appearance
// edit; false when the stack has no entry of that kind or a value is invalid.
// Setting the values an entry already has succeeds without a change.
[[nodiscard]] bool set_base_fill(Document&, const Uuid& owner, const AppearanceProperties& properties);
[[nodiscard]] bool set_base_stroke(Document&, const Uuid& owner, const AppearanceProperties& properties);

struct BasePaint final {
  FillIntent fill;                     // the default fill when the stack has none
  bool fill_enabled{};                 // false when the stack has no fill
  std::optional<StrokeIntent> stroke;  // empty when the stack has no stroke
  friend bool operator==(const BasePaint&, const BasePaint&) = default;
};
[[nodiscard]] BasePaint base_paint(const Document&, const Uuid& owner) noexcept;

}  // namespace vecto::core
