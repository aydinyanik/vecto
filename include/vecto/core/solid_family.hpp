#pragma once
// Solid family: the owner-keyed 3D solid tags (SolidIntent) of a document's objects.

#include "vecto/core/document_value_types.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct SolidIntent;

// Document's solid family, reached as `document.solids`. It holds only a reference
// to its Document (see detail::DocumentFamilies).
class SolidFamily final {
public:
  explicit SolidFamily(Document& document) noexcept : document_(document) {}
  SolidFamily(const SolidFamily&) = delete;
  SolidFamily& operator=(const SolidFamily&) = delete;
  [[nodiscard]] const std::vector<SolidIntent>& solids() const noexcept;
  // The owner's solid tag, or null when the object is not 3D.
  [[nodiscard]] const SolidIntent* solid(const Uuid& owner) const noexcept;
  // Adds or replaces the owner's tag; false for an invalid tag or a missing owner.
  [[nodiscard]] bool set_solid(SolidIntent);
  // Removes the owner's tag and its solid.* tracks; false when it carries no tag.
  [[nodiscard]] bool remove_solid(const Uuid& owner);

private:
  friend class Document;
  // Const methods see a const Document, so reads never detach shared stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
