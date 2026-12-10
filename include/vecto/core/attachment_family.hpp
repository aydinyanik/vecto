#pragma once
// Attachment family: attachment roles and the attachment tags that bind objects to them.

#include "vecto/core/document_value_types.hpp"

#include <string>
#include <vector>

namespace vecto::core {

class Document;
struct AttachmentRole;
struct AttachmentTag;

// Document's attachment family, reached as `document.attachments`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class AttachmentFamily final {
public:
  explicit AttachmentFamily(Document& document) noexcept : document_(document) {}
  AttachmentFamily(const AttachmentFamily&) = delete;
  AttachmentFamily& operator=(const AttachmentFamily&) = delete;
  [[nodiscard]] const std::vector<AttachmentRole>& attachment_roles() const noexcept;
  [[nodiscard]] const std::vector<AttachmentTag>& attachment_tags() const noexcept;
  [[nodiscard]] const AttachmentTag* attachment_tag(const Uuid&) const noexcept;
  [[nodiscard]] const AttachmentRole* attachment_role(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_attachment_role(std::string name);
  [[nodiscard]] bool rename_attachment_role(const Uuid&,std::string);
  [[nodiscard]] bool set_attachment_tag(AttachmentTag);
  [[nodiscard]] bool remove_attachment_tag(const Uuid&);
  [[nodiscard]] bool valid_attachments() const noexcept;
  [[nodiscard]] std::vector<AttachmentRole>& mutable_attachment_roles();

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
