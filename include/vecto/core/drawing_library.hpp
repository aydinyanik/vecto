#pragma once
// Drawing assets (docs/features/painting-and-animation.md Stage 12c).
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <optional>
#include <utility>

namespace vecto::core {

class Document;

// Prepares a saved copy of Drawing Layer `layer` that holds only the drawings exposed in
// [range.first, range.second) (every exposed drawing without a range) with that timing,
// moved to start at frame 0: a cycle. Takes, Show Drawing, dialogue and library links
// are dropped; the mouth chart keeps the phonemes of kept drawings. False when nothing
// is exposed there.
[[nodiscard]] bool isolate_drawing_cycle(Document& document, const Uuid& layer,
                                         std::optional<std::pair<std::int32_t, std::int32_t>> range = std::nullopt);

}  // namespace vecto::core
