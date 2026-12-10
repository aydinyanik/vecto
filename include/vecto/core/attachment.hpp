#pragma once
#include "document_primitives.hpp"
namespace vecto::core {
struct AttachmentRole final {
  Uuid id; std::string name;
  friend bool operator==(const AttachmentRole&,const AttachmentRole&)=default;
};
struct AttachmentTag final {
  Uuid id,owner,role;
  std::optional<Point> parent_bounds; // normalized parent-local bounds; null = manual
  friend bool operator==(const AttachmentTag&,const AttachmentTag&)=default;
};
class Document;
[[nodiscard]] AffineTransform attachment_local_matrix(const Document&,const Uuid&);
[[nodiscard]] std::optional<Rect> attachment_geometry_bounds(const Document&,const Uuid&);
}
