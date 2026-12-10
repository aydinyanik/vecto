#pragma once

#include "vecto/core/evaluator.hpp"
#include <unordered_map>

namespace vecto::core {

[[nodiscard]] bool document_has_patterns(const Document& document) noexcept;
// One Pattern scope over each enabled Pattern's contiguous member items. `order`
// is the shared hierarchy paint order (four slots per node; Pattern takes +2).
void append_pattern_scopes(const Document& document, EvaluatedScene& scene,
                           const std::unordered_map<Uuid, std::size_t>& order);
// Completes the Pattern scope at `index` after its nested scopes have final bounds.
// An unchanged tile from `previous` is reused, keeping caches and damage stable.
void finish_pattern_scope(const Document& document, EvaluatedScene& scene, std::size_t index,
                          const EvaluatedScene* previous);
// Binds every Pattern fill to its referenced tile. A tile never contains its own
// binding, so a Pattern filled with itself paints nothing instead of recursing.
void bind_pattern_materials(EvaluatedScene& scene);

} // namespace vecto::core
