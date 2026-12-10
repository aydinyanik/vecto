#pragma once
#include "vecto/core/document_value_types.hpp"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
enum class SimilarProperty {
  fill_color, stroke_color, fill_stroke_color, fill_paint, stroke_paint,
  stroke_width, stroke_style, opacity, blend_mode, style_tags, effects, appearance,
  object_type, width, height, size, aspect_ratio, rotation,
  font_family, font_style, font_size, text_formatting
};
enum class SemanticEntryMode { active, any_enabled, whole_stack };
enum class SemanticPaintTarget { either, fill, stroke };
enum class SemanticCombine { replace, add, subtract, intersect };
enum class SemanticScope { context, document, selection, branches };
enum class SemanticConditionKind { similar, type, name_contains, name_prefix, using_swatch,
                                   using_style, using_pattern, using_instance };
struct SemanticCondition final {
  SemanticConditionKind kind{SemanticConditionKind::similar};
  SimilarProperty property{SimilarProperty::fill_color};
  std::string value;
  Uuid resource;
  double tolerance{}; // Color: CIELAB delta E; rotation: degrees; other numbers: %.
  SemanticEntryMode entries{SemanticEntryMode::any_enabled};
  SemanticPaintTarget paint_target{SemanticPaintTarget::either};
  bool identity{}; // Style tags: linked identity; effects: types only.
};
struct SemanticSelectionQuery final {
  std::vector<SemanticCondition> conditions; // AND against one fixed reference at a time.
  std::vector<Uuid> references;
  std::vector<Uuid> original;
  std::optional<Uuid> context; // Entered group, otherwise active artboard.
  std::optional<Uuid> active_entry;
  SemanticScope scope{SemanticScope::context};
  SemanticCombine combine{SemanticCombine::replace};
  bool include_hidden{}, include_locked{}, include_sources{};
};
struct SemanticObjectBounds final {
  Uuid owner;
  double x{}, y{}, width{}, height{}; // Evaluated world-space visual bounds.
};
struct SemanticAppearanceSource final {
  Uuid owner, source; // Evaluated provenance; an occurrence is never a selection ID.
};
// Immutable current-frame snapshot. Signatures are cached lazily, once per object;
// tolerance edits never re-evaluate geometry or serialize a whole document.
class SemanticSelectionIndex final {
 public:
  SemanticSelectionIndex(const Document&, std::vector<SemanticObjectBounds>,
                         std::vector<SemanticAppearanceSource> = {});
  ~SemanticSelectionIndex();
  SemanticSelectionIndex(SemanticSelectionIndex&&) noexcept;
  SemanticSelectionIndex& operator=(SemanticSelectionIndex&&) noexcept;
  [[nodiscard]] std::vector<Uuid> select(const SemanticSelectionQuery&) const;
  [[nodiscard]] const std::vector<SemanticObjectBounds>& bounds() const noexcept;
  [[nodiscard]] const Document& document() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::core
