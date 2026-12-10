#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/blend_mode.hpp"

#include <optional>
#include <vector>

namespace vecto::core {
class Document;
struct Layer3DIntent;

// Borrows its Document. Returned pointers remain valid until the store is mutated.
class Layer3DFamily final {
 public:
  explicit Layer3DFamily(Document& document) noexcept : document_(document) {}
  Layer3DFamily(const Layer3DFamily&) = delete;
  Layer3DFamily& operator=(const Layer3DFamily&) = delete;
  [[nodiscard]] const std::vector<Layer3DIntent>& all() const noexcept;
  [[nodiscard]] const Layer3DIntent* find(const Uuid& owner) const noexcept;
  [[nodiscard]] bool set(Layer3DIntent);
  [[nodiscard]] bool remove(const Uuid& owner);

 private:
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

[[nodiscard]] bool valid_layer_3d_owner(const Document&, const Uuid&) noexcept;
// Includes the node itself when it is a layer boundary.
[[nodiscard]] std::optional<Uuid> enclosing_layer_3d(const Document&, const Uuid&);
[[nodiscard]] bool supports_object_blend_mode(const Document&, const Uuid&, BlendMode) noexcept;
}  // namespace vecto::core
