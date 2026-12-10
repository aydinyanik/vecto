#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/graph_texture_source.hpp"
#include <span>
#include <optional>
#include <vector>
#include <unordered_map>
namespace vecto::core {
class Document;
struct SurfaceMaterial;
struct GltfMapping;
struct SurfaceMaterialTag;
struct FieldAssignment;
struct SurfaceSlot;
struct NodeGraphTag;
struct ResolvedSurfaceMaterial;
struct DocumentSurfaceMaterials;
class SurfaceMaterialFamily final {
public:
  explicit SurfaceMaterialFamily(Document& document) noexcept : document_(document) {}
  [[nodiscard]] const DocumentSurfaceMaterials& all() const noexcept;
  [[nodiscard]] const SurfaceMaterial* find(const Uuid&) const noexcept;
  // A Material's graph (shader-graph.md 4.2), or null for a Material without one.
  [[nodiscard]] const NodeGraphTag* graph(const Uuid& material) const noexcept;
  [[nodiscard]] NodeGraphTag* mutable_graph(const Uuid& material);
  // Replaces a Material's graph; refused unless it is a valid Material graph
  // (valid_material_graph).
  [[nodiscard]] bool set_graph(const Uuid& material, NodeGraphTag);
  // The source of a texture node of a Material's graph (shader-graph.md 5.5): an Image for
  // Image Texture, or a texture embedded in an imported glTF reference; an artboard, a group
  // with non-empty bounds or a 2D Material object channel for Canvas Texture. Refused when missing, of the wrong kind or when it would create an
  // artwork dependency cycle.
  [[nodiscard]] bool set_graph_texture_source(const Uuid& material, const Uuid& node, GraphTextureSource);
  [[nodiscard]] const SurfaceMaterialTag* find_tag(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create(SurfaceMaterial);
  [[nodiscard]] SurfaceMaterialTag* mutable_tag(const Uuid&);
  [[nodiscard]] bool set_fields(const Uuid&, std::vector<FieldAssignment>);
  [[nodiscard]] bool set_mapping_field(const Uuid&, unsigned field, double);
  [[nodiscard]] bool rename(const Uuid&, std::string);
  [[nodiscard]] std::vector<Uuid> users(const Uuid&) const;
  [[nodiscard]] Uuid assign(SurfaceMaterialTag);
  [[nodiscard]] bool rename_tag(const Uuid&, std::string);
  [[nodiscard]] bool set_enabled(const Uuid&, bool);
  [[nodiscard]] bool remove_tag(const Uuid&);
  [[nodiscard]] Uuid duplicate(const Uuid&);
  [[nodiscard]] bool erase(const Uuid&);
  // Reset to Imported: builds an imported Material's graph again from its file (4.6).
  [[nodiscard]] bool reset_imported(const Uuid&);
  [[nodiscard]] bool edit_tag(const Uuid&, const Uuid&, std::optional<SurfaceSlot>);
  [[nodiscard]] std::vector<SurfaceSlot> surface_slots(const Uuid&) const;
  [[nodiscard]] bool copy_tags(const Document&,const std::unordered_map<std::string,Uuid>&);
  void advance_revision(const Uuid&, const std::string&);
  void import_assignments(const Uuid& reference, std::span<const Uuid> proxies, bool restore = false);
  [[nodiscard]] ResolvedSurfaceMaterial resolve(const Uuid& owner, const SurfaceSlot&, bool double_sided) const;
  // The Material of a single-surface object (a parametric 3D primitive): its own or the
  // nearest inherited enabled All Slots tag, else the matte fallback.
  [[nodiscard]] ResolvedSurfaceMaterial resolve_object(const Uuid& owner) const;
private:
  // Document owns the family and its storage; no external borrow survives mutation.
  Document& document_;
};
}
