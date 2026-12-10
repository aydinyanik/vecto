#pragma once
#include <string>
#include <functional>
#include <iosfwd>
#include <span>
#include "vecto/core/document_value_types.hpp"
namespace vecto::core {
class Document;
struct Json;
struct DocumentSurfaceMaterials;
struct SurfaceMaterialTag;
struct SurfaceMaterial;
using WriteMaterialTagFields=std::function<void(std::ostream&,const SurfaceMaterialTag&)>;
using ReadMaterialTagFields=std::function<bool(const Json*,SurfaceMaterialTag&)>;
// A Material's graph (shader-graph.md 14) through the document's node-graph codec.
using WriteMaterialGraph=std::function<void(std::ostream&,const SurfaceMaterial&)>;
using ReadMaterialGraph=std::function<bool(const Json&,SurfaceMaterial&)>;
[[nodiscard]] std::string encode_surface_materials(const DocumentSurfaceMaterials&,const WriteMaterialTagFields&,
                                                   const WriteMaterialGraph& = {});
[[nodiscard]] bool decode_surface_materials(const Json&, DocumentSurfaceMaterials&,const ReadMaterialTagFields&,
                                            const ReadMaterialGraph& = {});
// Schema 160 upgrade: before it, 3D primitives drew both faces whatever their Material's
// Double Sided. Each Material shading one of `primitives` turns Double Sided on (base value
// and keys) so older files keep their look.
void upgrade_primitive_double_sided(Document&, std::span<const Uuid> primitives);
}
