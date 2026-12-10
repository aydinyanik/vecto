#pragma once
// Per-Instance property overrides of a source's nodes (INSTANCE-002). An Instance
// stores only the values it changes; every other property stays linked to its source.
#include "vecto/core/animation_value.hpp"
#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct InstanceIntent;
struct InstanceOverride;

inline constexpr std::size_t kMaximumInstanceOverrides = 4096;
// An override's track address, owned by its Instance: instance.override.<override id>.
inline constexpr std::string_view kInstanceOverridePrefix = "instance.override.";
[[nodiscard]] std::string instance_override_address(const Uuid& override);

// The node an override applies to in the Instance's current source; nullopt while it
// is dormant (its node left the source, or the source was swapped).
[[nodiscard]] std::optional<Uuid> instance_override_target(const Document&, const InstanceIntent&,
                                                           const InstanceOverride&);
// Whether `target` is the Instance's source or one of its descendants.
[[nodiscard]] bool instance_view_node(const Document&, const InstanceIntent&, const Uuid& target);
// Whether `property` of the view node `target` may be overridden: a non-reference field
// of the target's own authored record, except the source root's transform, enabled state
// and visibility, which are the Instance's own.
[[nodiscard]] bool instance_property_overridable(const Document&, const InstanceIntent&, const Uuid& target,
                                                 std::string_view property);
// Every property of the view node `target` an override may change.
[[nodiscard]] std::vector<std::string> instance_overridable_properties(const Document&, const InstanceIntent&,
                                                                       const Uuid& target);
// The override of `property` on `target`, active or dormant.
[[nodiscard]] const InstanceOverride* find_instance_override(const InstanceIntent&, const Uuid& target,
                                                             std::string_view property) noexcept;
// Unique ids and (path, property) pairs, non-empty paths and descriptor-backed
// properties; an active override's value must have its target property's type.
[[nodiscard]] bool valid_instance_overrides(const Document&, const InstanceIntent&);

// Writes the Instance's active overrides into `document`, a copy of the document they
// apply to (overrides never write authored intent). Returns the nodes written; a
// value the target property now refuses is skipped and its override reported.
struct InstanceOverrideWrites final {
  std::vector<Uuid> nodes;
  std::vector<Uuid> rejected;
};
InstanceOverrideWrites write_instance_overrides(Document& document, const InstanceIntent& instance);

}  // namespace vecto::core
