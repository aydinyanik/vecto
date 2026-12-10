#pragma once
// Object constraint family: the owner-keyed constraint tag records of a Document
// (types in object_constraint.hpp).

#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace vecto::core {
class Document;
struct ConstraintTag;
struct FieldAssignment;
struct ObjectConstraints;

// Borrows its Document. Returned pointers remain valid until the store is mutated.
class ObjectConstraintFamily final {
 public:
  explicit ObjectConstraintFamily(Document& document) noexcept : document_(document) {}
  ObjectConstraintFamily(const ObjectConstraintFamily&) = delete;
  ObjectConstraintFamily& operator=(const ObjectConstraintFamily&) = delete;
  [[nodiscard]] const std::vector<ObjectConstraints>& all() const noexcept;
  [[nodiscard]] const ObjectConstraints* find(const Uuid& owner) const noexcept;
  // The tag with this id and its owner, or null.
  [[nodiscard]] const ConstraintTag* tag(const Uuid& tag) const noexcept;
  [[nodiscard]] std::optional<Uuid> owner_of_tag(const Uuid& tag) const noexcept;
  [[nodiscard]] ConstraintTag* mutable_tag(const Uuid& tag);
  // Replaces the owner's ordered tags (empty removes the record). Validates owner,
  // locks, identities and values, and prunes tracks of removed tags and targets.
  [[nodiscard]] bool set(const Uuid& owner, std::vector<ConstraintTag> tags);
  // The record's Field list (only for owners without their own; see field_layers_in).
  [[nodiscard]] const std::vector<FieldAssignment>* fields(const Uuid& owner) const noexcept;
  [[nodiscard]] std::vector<FieldAssignment>* mutable_fields(const Uuid& owner);
  [[nodiscard]] bool set_fields(const Uuid& owner, std::vector<FieldAssignment> fields);
  // After in-place value writes (authored descriptors): validates the owner's tags and
  // marks the owner changed.
  [[nodiscard]] bool commit_values(const Uuid& owner);
  // Deletion cleanup: drops records of erased owners, clears erased targets (the
  // entries and their animation stay) and removes erased Field sources.
  void erase_references(const std::function<bool(const Uuid&)>& erased);

 private:
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
