#include "skia_rig_weight_overlay.hpp"

#include "skia_scene_draw_internal.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageFilter.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/effects/SkColorMatrix.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/raster_warp_mesh.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

namespace vecto::renderer {
namespace {
// Unweighted artwork: grey diagonal stripes. The rainbow holds no grey, and unlike a
// checkerboard these cannot be read as transparency.
constexpr SkColor4f kStripeDark{0.40F, 0.40F, 0.40F, 1};
constexpr SkColor4f kStripeLight{0.56F, 0.56F, 0.56F, 1};
constexpr float kStripePeriod = 12;  // logical pixels along each axis
constexpr float kOutlineWidth = 2;   // logical pixels

struct Vertex final {
  SkPoint position;
  SkPoint texel;
};

// Weights keep their own texture so a color lookup happens per pixel. Rainbow runs
// blue, cyan, green, yellow, red with the weight; below the smallest stored weight
// nothing draws and the unweighted pattern shows.
sk_sp<SkMeshSpecification> specification() {
  static const auto value = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {{A::Type::kFloat2, offsetof(Vertex, position), SkString("position")},
                            {A::Type::kFloat2, offsetof(Vertex, texel), SkString("texel")}};
    const V varyings[] = {{V::Type::kFloat2, SkString("texel")}};
    auto result = SkMeshSpecification::Make(attributes, sizeof(Vertex), varyings, SkString(R"(
      Varyings main(const in Attributes a) {
        Varyings v;
        v.position = a.position;
        v.texel = a.texel;
        return v;
      })"), SkString(R"(
      uniform float rainbow;
      uniform shader weights;
      // Mitchell cubic: its small negative lobes round the weight grid's cells, so the
      // edge of a weight is a curve rather than stair steps. Skia's own cubic image
      // sampling draws nothing as a mesh child, so the filter runs here.
      float mitchell(float x) {
        x = abs(x);
        if (x < 1.0) return (7.0 * x * x * x - 12.0 * x * x + 16.0 / 3.0) / 6.0;
        if (x < 2.0) return (-7.0 / 3.0 * x * x * x + 12.0 * x * x - 20.0 * x + 32.0 / 3.0) / 6.0;
        return 0.0;
      }
      float2 main(const in Varyings v, out half4 color) {
        float2 base = floor(v.texel - 0.5) + 0.5;
        float2 offset = v.texel - base;
        float4 sum = float4(0);
        for (int y = -1; y <= 2; ++y) {
          for (int x = -1; x <= 2; ++x) {
            float2 at = float2(float(x), float(y));
            sum += float4(weights.eval(base + at)) * mitchell(at.x - offset.x) * mitchell(at.y - offset.y);
          }
        }
        if (rainbow < 0.5) {
          float a = clamp(sum.a, 0.0, 1.0);
          color = half4(float4(clamp(sum.rgb, float3(0), float3(a)), a));
        } else if (sum.a < 0.002) {
          color = half4(0);
        } else {
          float s = clamp(sum.a, 0.0, 1.0) * 4.0;
          color = half4(clamp(s - 2.0, 0.0, 1.0), clamp(min(s, 4.0 - s), 0.0, 1.0), clamp(2.0 - s, 0.0, 1.0), 1.0);
        }
        return v.position;
      })"), SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification) throw std::runtime_error(result.error.c_str());
    return result.specification;
  }();
  return value;
}

// One image per weight texture on show; a raster image uploads once and frees its
// texture with the last reference. Bounded by the textures the overlay keeps alive.
sk_sp<SkImage> weight_image(const std::shared_ptr<const core::RigWeightTexture>& texture) {
  struct Entry final {
    std::weak_ptr<const core::RigWeightTexture> source;
    sk_sp<SkImage> image;
  };
  thread_local std::vector<Entry> images;
  std::erase_if(images, [](const Entry& entry) { return entry.source.expired(); });
  for (const auto& entry : images)
    if (entry.source.lock() == texture) return entry.image;
  const auto info = SkImageInfo::Make(texture->width, texture->height, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  auto pixels = SkData::MakeWithCopy(texture->rgba.data(), texture->rgba.size() * sizeof(texture->rgba[0]));
  auto image = SkImages::RasterFromData(info, std::move(pixels), info.minRowBytes());
  if (image) images.push_back({texture, image});
  return image;
}

void draw_weights(SkCanvas& canvas, const core::CanvasProjection& projection, const core::RigWeightOverlayMesh& part) {
  if (!part.weights || part.positions.empty() || part.indices.empty() || part.texels.size() != part.positions.size()) return;
  const auto image = weight_image(part.weights);
  if (!image) return;
  std::vector<Vertex> vertices;
  vertices.reserve(part.positions.size());
  SkRect bounds = SkRect::MakeEmpty();
  std::vector<SkPoint> points;
  points.reserve(part.positions.size());
  for (std::size_t i = 0; i < part.positions.size(); ++i) {
    const auto p = projection.world_to_physical(part.positions[i]);
    const SkPoint point{float(p.x), float(p.y)};
    points.push_back(point);
    vertices.push_back({point, {float(part.texels[i].x), float(part.texels[i].y)}});
  }
  bounds.setBounds(points);
  auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
  auto indices = SkMeshes::MakeIndexBuffer(part.indices.data(), part.indices.size() * sizeof(std::uint16_t));
  const float rainbow = part.rainbow ? 1.F : 0.F;
  auto uniforms = SkData::MakeWithCopy(&rainbow, sizeof(rainbow));
  // Texel fetches: the mesh program filters them itself.
  SkMesh::ChildPtr children[] = {image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest))};
  auto result = SkMesh::MakeIndexed(specification(), SkMesh::Mode::kTriangles, buffer, vertices.size(), 0, indices,
                                    part.indices.size(), 0, std::move(uniforms), children, bounds);
  if (!result.mesh.isValid()) return;
  // Inside the part's coverage only: the blender takes the mesh's color over the paint's.
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrcATop);
  canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
}

// Local units to physical pixels, for pixels drawn the way the scene draws them.
SkMatrix local_to_physical(const core::CanvasProjection& projection, const core::AffineTransform& world) {
  const auto at = [&](double x, double y) { return projection.world_to_physical(core::transform_point(world, {x, y})); };
  const auto origin = at(0, 0), x = at(1, 0), y = at(0, 1);
  return SkMatrix::MakeAll(float(x.x - origin.x), float(y.x - origin.x), float(origin.x), float(x.y - origin.y),
                           float(y.y - origin.y), float(origin.y), 0, 0, 1);
}

// Where the part can draw, in physical pixels.
SkRect part_bounds(const SkCanvas& canvas, const core::CanvasProjection& projection, const core::RigWeightOverlayMesh& part) {
  SkRect bounds = SkRect::MakeEmpty();
  const auto join = [&](const core::Rect& local, const SkMatrix& matrix) {
    bounds.join(matrix.mapRect(SkRect::MakeXYWH(float(local.x), float(local.y), float(local.width), float(local.height))));
  };
  for (const auto& raster : part.rasters) {
    const auto matrix = local_to_physical(projection, raster.world_matrix);
    if (raster.warp) {
      for (const auto& patch : raster.warp->patches) join(patch.target_bounds, matrix);
    } else if (raster.paint) {
      // A paint cel can reach past its frame: only the viewport bounds it.
      return canvas.getLocalClipBounds();  // overlay space, also under a rotated view
    } else {
      join(raster.local_bounds, matrix);
    }
  }
  if (part.clip) {
    const auto& box = part.clip->bounds;
    const auto a = projection.world_to_physical({box.x, box.y});
    const auto b = projection.world_to_physical({box.x + box.width, box.y + box.height});
    bounds.join(SkRect::MakeLTRB(float(std::min(a.x, b.x)), float(std::min(a.y, b.y)), float(std::max(a.x, b.x)),
                                 float(std::max(a.y, b.y))));
  }
  return bounds;
}

// The part's alpha, in whatever color: images and cels through the scene's own draw,
// so warps and resampling match what is on screen.
void draw_coverage(SkCanvas& canvas, const core::CanvasProjection& projection, const core::RigWeightOverlayMesh& part) {
  SceneDrawMetrics metrics;
  for (const auto& raster : part.rasters) {
    core::DrawItem item;
    item.owner = raster.owner;
    item.source = raster.source;
    item.image_key = raster.image_key;
    item.image_pixels = raster.image;
    item.paint_raster = raster.paint;
    item.raster_warp = raster.warp;
    item.local_bounds = raster.local_bounds;
    item.image_pending = true;  // nothing, not the missing-image placeholder, until it is resident
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.concat(local_to_physical(projection, raster.world_matrix));
    if (!detail::draw_paint_raster(canvas, item, metrics)) detail::draw_linked_image(canvas, item, metrics);
  }
  if (!part.clip) return;
  SkPathBuilder path;
  for (const auto& element : part.clip->elements) {
    const auto at = [&](std::size_t k) {
      const auto p = projection.world_to_physical(element.points[k]);
      return SkPoint{float(p.x), float(p.y)};
    };
    switch (element.verb) {
      case core::PathVerb::move: path.moveTo(at(0)); break;
      case core::PathVerb::line: path.lineTo(at(0)); break;
      case core::PathVerb::quadratic: path.quadTo(at(0), at(1)); break;
      case core::PathVerb::cubic: path.cubicTo(at(0), at(1), at(2)); break;
      case core::PathVerb::close: path.close(); break;
    }
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  canvas.drawPath(path.detach(), paint);
}

// Replaces the layer's colors, keeping its alpha.
void draw_stripes(SkCanvas& canvas, double device_scale) {
  const float period = kStripePeriod * float(device_scale);
  const SkPoint axis[] = {{0, 0}, {period, period}};
  // Slightly soft stops keep the diagonal edges from stair-stepping.
  const std::array<SkColor4f, 6> colors{kStripeDark, kStripeDark, kStripeLight, kStripeLight, kStripeDark, kStripeDark};
  const std::array<float, 6> stops{0.F, 0.46F, 0.5F, 0.96F, 1.F, 1.F};
  SkPaint paint;
  paint.setShader(SkShaders::LinearGradient(axis, SkGradient(SkGradient::Colors(colors, stops, SkTileMode::kRepeat), {})));
  paint.setBlendMode(SkBlendMode::kSrcIn);
  canvas.drawPaint(paint);
}

// The layer at `opacity` over a solid black outline hugging its coverage. Only the
// fill fades, and the outline stays outside so a faded fill never darkens.
sk_sp<SkImageFilter> outlined_fill(double opacity, double device_scale) {
  SkColorMatrix coverage;
  coverage.setScale(0, 0, 0, 4);
  coverage.postTranslate(0, 0, 0, -1.5F);
  const auto mask = [&] { return SkImageFilters::ColorFilter(SkColorFilters::Matrix(coverage), nullptr); };
  const float radius = kOutlineWidth * float(device_scale);
  auto outline = SkImageFilters::Blend(SkBlendMode::kDstOut, SkImageFilters::Dilate(radius, radius, mask()), mask());
  SkColorMatrix fade;
  fade.setScale(1, 1, 1, std::clamp(float(opacity), 0.F, 1.F));
  auto fill = SkImageFilters::ColorFilter(SkColorFilters::Matrix(fade), nullptr);
  sk_sp<SkImageFilter> layers[] = {std::move(outline), std::move(fill)};
  return SkImageFilters::Merge(layers, 2);
}
}  // namespace

void draw_rig_weight_overlay(SkCanvas& canvas, const core::CanvasProjection& projection,
                             std::span<const core::RigWeightOverlayMesh> parts, double device_scale) {
  const float margin = (kOutlineWidth + 2) * float(device_scale);
  for (const auto& part : parts) {
    auto bounds = part_bounds(canvas, projection, part);
    if (bounds.isEmpty()) continue;
    // A layer as small as the part, since each part filters its own.
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(bounds.makeOutset(margin, margin));
    SkPaint layer;
    layer.setImageFilter(outlined_fill(part.opacity, device_scale));
    canvas.saveLayer(nullptr, &layer);
    draw_coverage(canvas, projection, part);
    draw_stripes(canvas, device_scale);
    draw_weights(canvas, projection, part);
    canvas.restore();
  }
}
}  // namespace vecto::renderer
