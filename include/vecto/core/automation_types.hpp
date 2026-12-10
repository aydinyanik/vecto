#pragma once
// Python SDK-1 (docs/plans/vecto-python-sdk.md, docs/slices/API-031-python-sdk-core.md): the precise type token of a
// node (the creation-catalog kind that made it) and a read-only type catalog with the inspector's applicable
// properties per type. Both are describes of existing catalogs; nothing here changes a document.
#include "vecto/core/document_value_types.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct PropertyDefinition;

// `type` is the creation-catalog token (`shape.rectangle`, `cloner`, `modifier.generate.trim`, `field.linear`,
// `particles.emitter`, …), empty when no catalog names the node's authored intent (callers fall back to the coarse
// kind). `family` is the SDK family (primitive, path, text, group, instance, boolean, generator, modifier, deformer,
// field, effector, media, mask, physics, particles, rig, object); never empty for an existing node.
struct AutomationNodeType final {
  std::string type, family;
};
[[nodiscard]] AutomationNodeType automation_node_type(const Document&, const Uuid&);

// One creatable kind and the automation create method that makes it.
// dimension_create (API-043): a Live Dimension needs two attachment points, so the SDK creates it with
// Artboard.create_dimension rather than create(kind).
enum class TypeCreateMethod { create, generator_create, field_create, particles_create, dimension_create };
struct TypeSeed final {
  std::string kind, label;
  TypeCreateMethod method{TypeCreateMethod::create};
};
struct TypeCatalogEntry final {
  std::string type, family, label;
  TypeSeed create;                                       // how the SDK creates this type
  std::vector<const PropertyDefinition*> properties;     // inspector-applicable on a default-created instance
};
struct TypeCatalog final {
  std::vector<TypeCatalogEntry> types;
  std::vector<std::pair<std::string, std::string>> undescribed;  // seed kind, refusal code
};
// The creation, generator and particle catalogs and the Live Dimension as seeds (Fields/Effectors come from the desktop's menu catalog).
[[nodiscard]] std::vector<TypeSeed> automation_type_seeds();
// Creates every seed once in a private scratch editor through its automation create method (the desktop's creation
// commands) and reports each resulting type with the properties the inspector's eligibility accepts for it.
[[nodiscard]] TypeCatalog automation_type_catalog(std::span<const TypeSeed> seeds);
}  // namespace vecto::core
