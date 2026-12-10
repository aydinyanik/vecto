#pragma once
// Mask family: Mask hierarchy objects (mask_object.hpp), reached as `document.masks`.

#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <vector>

namespace vecto::core {

class Document;
struct HierarchyTarget;
struct MaskObjectIntent;

class MaskFamily final {
public:
  explicit MaskFamily(Document& document) noexcept : document_(document) {}
  MaskFamily(const MaskFamily&) = delete;
  MaskFamily& operator=(const MaskFamily&) = delete;
  [[nodiscard]] const std::vector<MaskObjectIntent>& all() const noexcept;
  [[nodiscard]] const MaskObjectIntent* find(const Uuid&) const noexcept;
  // Masks that are direct children of `owner`, in hierarchy (combination) order.
  [[nodiscard]] std::vector<const MaskObjectIntent*> masks_of(const Uuid& owner) const;
  // True when an enabled Mask directly under `owner` masks its whole output.
  [[nodiscard]] bool masks_output(const Uuid& owner) const noexcept;
  // Adds a Mask at `target`; empty for an invalid Mask or a locked/Instance parent.
  [[nodiscard]] Uuid create(const HierarchyTarget&, MaskObjectIntent);
  [[nodiscard]] bool replace(MaskObjectIntent);
  // Document validation: every Mask is valid with an eligible source and an unlinked master.
  [[nodiscard]] bool valid() const noexcept;
  // Gives `link` its own copies of the master's shared-setting animation tracks (fresh track
  // and key identities) and of its Style tags with their Mask FX, as a link made unique
  // keeps them. False when a Style tag could not be copied.
  [[nodiscard]] bool copy_shared_animation_and_fx(const Uuid& master, const Uuid& link);
  // Deletion cleanup: removes erased Masks, clears erased sources and makes Masks
  // linked to an erased master unique with its shared settings, animation and Mask FX.
  void erase_references(const std::function<bool(const Uuid&)>& erased);

private:
  friend class Document;
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
