#pragma once
// Plane family: the owner-keyed shadow-catcher planes (PlaneIntent) of a document's
// Nulls.

#include "vecto/core/document_value_types.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct PlaneIntent;

// Document's plane family, reached as `document.planes`. It holds only a reference
// to its Document (see detail::DocumentFamilies).
class PlaneFamily final {
public:
  explicit PlaneFamily(Document& document) noexcept : document_(document) {}
  PlaneFamily(const PlaneFamily&) = delete;
  PlaneFamily& operator=(const PlaneFamily&) = delete;
  [[nodiscard]] const std::vector<PlaneIntent>& planes() const noexcept;
  // The owner's plane, or null when the object is not a shadow catcher.
  [[nodiscard]] const PlaneIntent* plane(const Uuid& owner) const noexcept;
  // Adds or replaces the owner's plane; false for an invalid plane or an owner that
  // is not a plain Null (a Group without camera, composition or other role).
  [[nodiscard]] bool set_plane(PlaneIntent);
  // Removes the owner's plane and its plane.* tracks; false when it carries none.
  [[nodiscard]] bool remove_plane(const Uuid& owner);

private:
  friend class Document;
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

// A plane's owner must be a plain Null: a Group without camera, composition, layout or
// any other role.
[[nodiscard]] bool valid_plane_owner(const Document&, const Uuid& owner) noexcept;

}  // namespace vecto::core
