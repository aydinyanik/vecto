#include "skia_float_mesh.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace vecto::renderer::detail {
namespace {
struct Vertex { SkPoint position; SkColor4f color; };
sk_sp<SkMeshSpecification> specification() {
  static const auto value = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {
      {A::Type::kFloat2, offsetof(Vertex, position), SkString("xy")},
      {A::Type::kFloat4, offsetof(Vertex, color), SkString("rgba")}};
    const V varyings[] = {{V::Type::kFloat4, SkString("rgba")}};
    // Skia requires a mesh color tag. Match its untagged-canvas identity tag;
    // these numeric values remain linear and OCIO alone applies the display view.
    auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings,
      SkString(R"(Varyings main(const in Attributes a) {
        Varyings v; v.position=a.xy; v.rgba=a.rgba; return v;
      })"), SkString(R"(float2 main(const in Varyings v, out half4 color) {
        color=half4(v.rgba); return v.position;
      })"), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification) throw std::runtime_error(result.error.c_str());
    return result.specification;
  }();
  return value;
}
}
void warm_float_mesh() { (void)specification(); }
bool draw_float_triangles(SkCanvas& canvas, std::span<const SkPoint> positions,
                          std::span<const SkColor4f> colors, const SkPaint& paint) {
  if (positions.empty() || positions.size() != colors.size() || positions.size() % 3) return false;
  std::vector<Vertex> vertices;
  vertices.reserve(positions.size());
  for (std::size_t i=0; i<positions.size(); ++i) {
    auto c = colors[i];
    c.fR *= c.fA; c.fG *= c.fA; c.fB *= c.fA;
    vertices.push_back({positions[i], c});
  }
  auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
  SkRect bounds; bounds.setBounds(positions);
  auto result = SkMesh::Make(specification(), SkMesh::Mode::kTriangles, buffer,
      vertices.size(), 0, nullptr, {}, bounds);
  if (!result.mesh.isValid()) return false;
  canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
  return true;
}
}
