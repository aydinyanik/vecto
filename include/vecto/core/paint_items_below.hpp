#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"

#include <optional>
#include <vector>

namespace vecto::core {

// How many scene items are drawn below a Paint Layer. Items follow the
// hierarchy's draw order (children in order, parents before their contents).
// An empty layer has no item of its own, so it is placed by its position in the
// hierarchy; an empty cel by its Drawing Layer's (`fallback`).
[[nodiscard]] std::size_t paint_items_below(const Document& document, const std::vector<DrawItem>& items,
                                            const Uuid& layer, const std::optional<Uuid>& fallback);

}  // namespace vecto::core
