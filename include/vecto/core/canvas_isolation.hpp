#pragma once
#include "vecto/core/document_value_types.hpp"

#include <optional>
#include <vector>

namespace vecto::core {
class Document;

enum class CanvasIsolationMode { off, selected, hierarchies };

// Selection captured on entry, extended by duplicate/instance creation.
// Canvas-only; never authored or serialized.
struct CanvasIsolation final {
  CanvasIsolationMode mode{CanvasIsolationMode::off};
  std::vector<Uuid> roots;

  [[nodiscard]] bool active() const noexcept { return mode != CanvasIsolationMode::off; }
  [[nodiscard]] bool contains(const Document& document, const Uuid& owner) const;
  [[nodiscard]] bool visible(const Document& document, const Uuid& owner) const;
  // The outermost isolated ancestor is the boundary for canvas group picking.
  [[nodiscard]] std::optional<Uuid> root_for(const Document& document, const Uuid& owner) const;
  [[nodiscard]] std::vector<Uuid> roots_for_artboard(const Document& document, const Uuid& artboard) const;
  bool operator==(const CanvasIsolation&) const = default;
};
}  // namespace vecto::core
