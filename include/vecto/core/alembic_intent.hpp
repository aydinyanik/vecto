#pragma once
#include "vecto/core/alembic_source.hpp"
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
struct AlembicReferenceIntent final {
  std::string locator, fingerprint;
  std::shared_ptr<const AlembicSource> source; // Runtime only; never serialized.
  bool relative_path{true};
  friend bool operator==(const AlembicReferenceIntent& a, const AlembicReferenceIntent& b) {
    return a.locator == b.locator && a.fingerprint == b.fingerprint && a.relative_path == b.relative_path;
  }
};
struct AlembicProxy final {
  Uuid reference;
  std::string path; // Path plus schema is the binding, never the display name.
  AlembicSchema schema{AlembicSchema::xform};
  AlembicMatrix held_matrix{kAlembicIdentity}; // Full source-to-reference pose, not native TRS.
  bool held_visible{true};
  friend bool operator==(const AlembicProxy& a, const AlembicProxy& b) {
    return a.reference == b.reference && a.path == b.path && a.schema == b.schema &&
           a.held_matrix == b.held_matrix && a.held_visible == b.held_visible;
  }
};
class Document;
void sample_alembic_references(Document&, double frame);
void retain_alembic_poses(Document& save_copy, const Document& displayed);
[[nodiscard]] bool valid_alembic_references(const Document&) noexcept;
[[nodiscard]] const AlembicProxy* alembic_ancestor(const Document&, const Uuid&) noexcept;
} // namespace vecto::core
