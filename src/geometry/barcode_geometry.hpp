#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/pattern_grid.hpp"

#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
struct BarcodeIntent;
class BarcodeRuntime;

struct BarcodeGeometry final {
  std::shared_ptr<const CanonicalPath> path;
  std::vector<PatternGridMember> members;
  std::string diagnostic;
};

// Encodes uncached. Prefer barcode_geometry(), which shares results.
[[nodiscard]] BarcodeGeometry make_barcode_geometry(const BarcodeIntent&, BarcodeRuntime&);

// Converted geometry shared by the evaluator, bounds queries, path conversion and
// inspector diagnostics. Entries hold converted paths only, never a library lease;
// the cache is bounded by total path elements. Throws when the runtime is
// unavailable or the intent is invalid. Without a runtime, one is acquired on a miss.
[[nodiscard]] std::shared_ptr<const BarcodeGeometry> barcode_geometry(const BarcodeIntent&,
                                                                      BarcodeRuntime* runtime = nullptr);

// Empty when the runtime is missing or the intent is invalid.
[[nodiscard]] CanonicalPath make_barcode_path(const BarcodeIntent&);
[[nodiscard]] Rect barcode_bounds(const BarcodeIntent&);
}
