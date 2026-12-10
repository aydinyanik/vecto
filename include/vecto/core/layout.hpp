#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include <string>
#include <memory>
#include <unordered_map>

namespace vecto::core {

struct LayoutSlot final {
  Uuid owner;
  Rect measurement;
  Rect slot;
  AffineTransform input;
  LayoutContent content{LayoutContent::keep_size};
  friend bool operator==(const LayoutSlot&, const LayoutSlot&) = default;
};
struct LayoutResult final {
  Rect frame;
  Rect content_frame;
  LayoutSettings settings;
  std::string active_variant;
  std::vector<LayoutSlot> items;
  std::unordered_map<std::string, std::size_t> item_indices;
  std::vector<std::string> diagnostics;
  [[nodiscard]] const LayoutSlot* item(const Uuid& id) const {
    const auto found = item_indices.find(id.text());
    return found == item_indices.end() ? nullptr : &items[found->second];
  }
};

struct EvalContext;
struct LayoutEvaluationCache;
// Memoizes the layouts of one Document object while it is not edited, for every thread that reads
// it (world matrices included). Layout Fields sample under `fields`; with `layout_fields` false,
// layouts are solved without them. The document must not be edited, assigned or destroyed while
// bound; copies are unbound.
class LayoutEvaluationScope final {
 public:
  explicit LayoutEvaluationScope(const Document&);
  LayoutEvaluationScope(const Document&, const EvalContext& fields, bool layout_fields = true);
  ~LayoutEvaluationScope();
  LayoutEvaluationScope(const LayoutEvaluationScope&) = delete;
  LayoutEvaluationScope& operator=(const LayoutEvaluationScope&) = delete;
 private:
  const Document& document_;
  std::unique_ptr<LayoutEvaluationCache> cache_;
};
// The layout evaluation bound to `document`, or null.
[[nodiscard]] LayoutEvaluationCache* bound_layout_evaluation(const Document& document) noexcept;

[[nodiscard]] const LayoutIntent* layout_of(const Document&, const Uuid&) noexcept;
[[nodiscard]] LayoutIntent* mutable_layout_of(Document&, const Uuid&);
[[nodiscard]] bool layout_managed(const Document&, const Uuid&) noexcept;
[[nodiscard]] Uuid layout_content_source(const Document&, const Uuid&);
[[nodiscard]] bool layout_resize_supported(const Document&, const Uuid&) noexcept;
[[nodiscard]] Rect layout_intrinsic_frame(const Document&, const Uuid&);
[[nodiscard]] LayoutResult evaluate_layout(const Document&, const Uuid&);
[[nodiscard]] AffineTransform layout_input_matrix(const Document&, const Uuid&);
[[nodiscard]] std::optional<Rect> layout_assigned_frame(const Document&, const Uuid&);
[[nodiscard]] bool layout_has_dynamic_input(const Document&, const Uuid&);

} // namespace vecto::core
