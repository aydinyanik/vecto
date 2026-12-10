#pragma once

#include "vecto/core/document_primitives.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct DrawItem;

constexpr bool is_blend_source_kind(NodeKind kind) noexcept {
  return kind == NodeKind::path ||
      (kind >= NodeKind::rectangle && kind <= NodeKind::background) ||
      kind == NodeKind::text || kind == NodeKind::group ||
      kind == NodeKind::layout || kind == NodeKind::instance ||
      kind == NodeKind::bend || kind == NodeKind::boolean_compound ||
      kind == NodeKind::generate_modifier || kind == NodeKind::blend;
}

bool blend_source_contains(const Document& document, const Uuid& root,
                           const Uuid& node);
std::vector<const DrawItem*> collect_blend_source_items(
    const Document& document, const Uuid& root,
    const std::vector<DrawItem>& items);

}  // namespace vecto::core
