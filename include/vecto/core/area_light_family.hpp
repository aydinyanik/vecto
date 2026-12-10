#pragma once
// Area light family: the owner-keyed area lights (AreaLightIntent) of a document's
// Nulls.

#include "vecto/core/document_value_types.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct AreaLightIntent;

// Document's area light family, reached as `document.area_lights`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class AreaLightFamily final {
public:
  explicit AreaLightFamily(Document& document) noexcept : document_(document) {}
  AreaLightFamily(const AreaLightFamily&) = delete;
  AreaLightFamily& operator=(const AreaLightFamily&) = delete;
  [[nodiscard]] const std::vector<AreaLightIntent>& area_lights() const noexcept;
  // The owner's light, or null when the object is not an area light.
  [[nodiscard]] const AreaLightIntent* area_light(const Uuid& owner) const noexcept;
  // Adds or replaces the owner's light; false for an invalid light or an owner that is
  // not a plain Null (valid_plane_owner) or that already is a shadow catcher.
  [[nodiscard]] bool set_area_light(AreaLightIntent);
  // Removes the owner's light and its area_light.* tracks; false when it carries none.
  [[nodiscard]] bool remove_area_light(const Uuid& owner);

private:
  friend class Document;
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
