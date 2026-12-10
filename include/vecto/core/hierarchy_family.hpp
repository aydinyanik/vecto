#pragma once
// Hierarchy edit family: moving hierarchies (optionally preserving animation), releasing modifiers,
// collapsing branches, duplicating hierarchies and creating linked instances.

#include "vecto/core/document_primitives.hpp"

#include <string>
#include <vector>

namespace vecto::core {

class Document;
struct ActionResult;
struct CollapsedBranch;
struct HierarchyAnimationChoices;
enum class HierarchyAnimationMode;
struct HierarchyTarget;

// Document's hierarchy edit family, reached as `document.hierarchy`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class HierarchyFamily final {
public:
  explicit HierarchyFamily(Document& document) noexcept : document_(document) {}
  HierarchyFamily(const HierarchyFamily&) = delete;
  HierarchyFamily& operator=(const HierarchyFamily&) = delete;
  [[nodiscard]] bool is_releasable_modifier(const Uuid& id) const noexcept;
  [[nodiscard]] bool release_has_animation(const std::vector<Uuid>& ids) const;
  // Promotes direct children in place. Failure leaves document and output untouched.
  [[nodiscard]] bool release_modifiers(const std::vector<Uuid>& ids,
      bool preserve_animation, double frame, std::vector<Uuid>* promoted = nullptr);
  [[nodiscard]] ActionResult collapse_eligibility(const std::vector<Uuid>& roots) const;
  [[nodiscard]] ActionResult replace_collapsed_branches(std::vector<CollapsedBranch> branches);
  [[nodiscard]] bool move_hierarchy(const std::vector<Uuid> &ids,
                                    const HierarchyTarget &target, bool preserve_current = true);
  [[nodiscard]] HierarchyAnimationChoices hierarchy_animation_choices(
      const std::vector<Uuid>& ids, const HierarchyTarget& target, bool new_parent = false, double frame = 0) const;
  [[nodiscard]] bool move_hierarchy_animated(const std::vector<Uuid>& ids,
      const HierarchyTarget& target, HierarchyAnimationMode mode, double frame,
      bool new_parent = false);
  [[nodiscard]] std::vector<Uuid>
  duplicate_hierarchy(const std::vector<Uuid> &ids,
                      const HierarchyTarget &target, std::string* error = nullptr, bool link_audio_chains = false);
  [[nodiscard]] std::vector<Uuid>
  create_linked_instances(
      const std::vector<Uuid> &ids, const HierarchyTarget &target,
      std::string* error = nullptr);

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
