#pragma once

#include <cmath>
#include <string_view>

namespace vecto::core {

// Distances and light direction are modifier-local. Positive angles turn toward
// +Y (clockwise on the canvas); smoothing is a boundary arc-length radius.
struct EdgeHighlightIntent final {
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) double M{D};
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
  friend bool operator==(const EdgeHighlightIntent&, const EdgeHighlightIntent&) = default;
};

template <class Intent, class Visitor>
bool visit_highlight_number(Intent& intent, std::string_view property, Visitor&& visit) {
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) \
  if (property == "highlight." #M) { visit(intent.M, LOW, HIGH); return true; }
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
  return false;
}

inline bool valid_edge_highlight(const EdgeHighlightIntent& intent) noexcept {
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) \
  if (!std::isfinite(intent.M) || intent.M < LOW || intent.M > HIGH) return false;
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
  return true;
}

}  // namespace vecto::core
