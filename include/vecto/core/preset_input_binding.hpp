#pragma once
#include "vecto/core/document_value_types.hpp"
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
// Structural placement metadata. Only attachments authored by this preset travel
// when an input changes; the supplied object's own children and FX stay with it.
struct PresetInputAttachments final {
  Uuid object;
  std::vector<Uuid> children, style_tags, graphs;
  friend bool operator==(const PresetInputAttachments&, const PresetInputAttachments&) = default;
};
struct PresetInputSlot final {
  Uuid id;
  std::string name;
  bool owned{}, required{}, collection{};
  std::vector<std::string> accepted_kinds;
  std::vector<Uuid> objects;
  std::vector<Uuid> defaults;
  std::optional<Uuid> parent;
  std::vector<PresetInputAttachments> attachments;
  friend bool operator==(const PresetInputSlot&, const PresetInputSlot&) = default;
};
struct PresetPlacement final {
  Uuid id;
  std::string name;
  bool attachment_only{};
  std::vector<Uuid> members;
  std::vector<Uuid> controls, groups;
  std::vector<PresetInputSlot> inputs;
  std::shared_ptr<const std::string> fallback_document;
  std::vector<std::pair<Uuid, Uuid>> source_bindings;
  friend bool operator==(const PresetPlacement& a, const PresetPlacement& b) {
    return a.id == b.id && a.name == b.name && a.attachment_only == b.attachment_only && a.members == b.members &&
        a.controls == b.controls && a.groups == b.groups && a.inputs == b.inputs && a.source_bindings == b.source_bindings &&
        (a.fallback_document == b.fallback_document || (a.fallback_document && b.fallback_document && *a.fallback_document == *b.fallback_document));
  }
};
}  // namespace vecto::core
