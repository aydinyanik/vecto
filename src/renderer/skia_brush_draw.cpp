#include "skia_blend_mode.hpp"
#include "skia_brush_mesh.hpp"
#include "skia_brush_texture.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/brush_grain.hpp"
#include "vecto/core/material.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <list>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {
constexpr std::size_t kCacheBytes = 24U * 1024U * 1024U;
constexpr std::size_t kImageBytes = 8U * 1024U * 1024U;
struct BrushResource final {
  std::weak_ptr<const geometry::BrushCoverage> owner;
  SkColor4f base{};
  std::optional<core::PathLengthMaterialIntent> gradient;
  std::vector<SkColor4f> colors;
  std::vector<SkPath> paths;
  BrushMesh mesh;
  // Glaze meshes: overlap-free mark groups; Intense Glaze adds its flow pass.
  std::vector<BrushMesh> glaze_meshes;
  BrushMesh flow_mesh;
  std::vector<SkColor4f> flow_colors, cap_colors;
  sk_sp<SkImage> image;
  sk_sp<SkShader> texture;
  sk_sp<SkShader> contact;
  bool texture_built{};
  std::array<SkScalar, 4> linear{};
  SkPoint origin{};
  std::size_t image_bytes{}, path_bytes{}, contact_bytes{};
  std::uint64_t draws{};
  std::size_t bytes() const {
    std::size_t glaze{flow_mesh.bytes};
    for (const auto& group : glaze_meshes) glaze += group.bytes;
    return image_bytes + path_bytes + contact_bytes + mesh.bytes + glaze +
        (colors.capacity() + flow_colors.capacity() + cap_colors.capacity()) * sizeof(SkColor4f);
  }
};
struct BrushCache final {
  std::list<BrushResource> entries;
  GrRecordingContext* context{};
};
BrushCache& brush_cache() { return render_caches().get<BrushCache>(); }

BrushResource& resources(const core::EvaluatedAppearanceEntry& entry,
                         SkColor4f base, SceneDrawMetrics& metrics) {
  auto& entries = brush_cache().entries;
  const auto gradient = entry.path_length_material &&
      entry.path_length_material->mode == core::PathGradientMode::along_curve
      ? entry.path_length_material : std::nullopt;
  for (auto it = entries.begin(); it != entries.end();) {
    const auto owner = it->owner.lock();
    if (!owner || (owner == entry.brush_coverage &&
        (it->base != base || it->gradient != gradient))) {
      it = entries.erase(it);
    } else if (owner == entry.brush_coverage) {
      entries.splice(entries.begin(), entries, it);
      return entries.front();
    } else ++it;
  }
  auto& resource = entries.emplace_front();
  resource.owner = entry.brush_coverage;
  resource.base = base;
  resource.gradient = gradient;
  resource.colors.reserve(entry.brush_coverage->marks.size());
  // Sort stops once; `gradient` outlives the loop and is not modified.
  const auto prepared = gradient ? geometry::prepare_path_gradient(*gradient)
                                 : geometry::PreparedPathGradient{};
  for (const auto& mark : entry.brush_coverage->marks) {
    auto color = resource.base;
    if (mark.color) color = working_color(*mark.color);
    else if (gradient) color = working_color(geometry::to_document_color(
        geometry::sample_path_gradient(prepared, mark.position)));
    color.fA = static_cast<float>(std::clamp(color.fA * mark.opacity, 0.0, 1.0));
    resource.colors.push_back(color);
  }
  ++metrics.brush_cache_misses;
  return resource;
}

void prepare_paths(BrushResource& resource, const geometry::BrushCoverage& coverage,
                   SceneDrawMetrics& metrics) {
  if (!resource.paths.empty()) return;
  resource.paths.reserve(coverage.marks.size());
  for (const auto& mark : coverage.marks) {
    SkPathBuilder builder;
    builder.setFillType(mark.even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
    for (const auto& contour : mark.contours) {
      if (contour.empty()) continue;
      builder.moveTo(static_cast<float>(contour.front().x), static_cast<float>(contour.front().y));
      for (std::size_t i = 1; i < contour.size(); ++i)
        builder.lineTo(static_cast<float>(contour[i].x), static_cast<float>(contour[i].y));
      builder.close();
    }
    resource.paths.push_back(builder.detach());
    resource.path_bytes += resource.paths.back().approximateBytesUsed();
    ++metrics.brush_path_builds;
  }
}

void set_brush_color(SkPaint& paint, SkColor4f color) {
  // Keep the shared floating working-color shader on the vector fallback too.
  set_working_color(paint, core::Color{color.fR, color.fG, color.fB, color.fA,
                                      core::ColorSpace::linear_srgb});
}

// Textured strokes are drawn whole and then masked per pixel inside their layer.
void mask_texture(SkCanvas& canvas, const core::EvaluatedAppearanceEntry& entry, BrushResource& resource) {
  const auto& coverage = *entry.brush_coverage;
  if (!coverage.texture) return;
  if (!resource.texture_built) {
    resource.texture = brush_texture_shader(*coverage.texture);
    resource.texture_built = true;
  }
  apply_brush_texture(canvas, resource.texture,
      SkRect::MakeXYWH(coverage.bounds.x, coverage.bounds.y, coverage.bounds.width, coverage.bounds.height).makeOutset(2, 2),
      core::brush_grain_builds_up(coverage.texture->layers));
}

sk_sp<SkBlender> runtime_blender(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForBlender(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Brush blender compilation failed: %s\n", compiled.errorText.c_str());
  return compiled.effect ? compiled.effect->makeBlender(nullptr) : nullptr;
}
// Glazes keep the strongest mark at each pixel. Geometric marks are in ascending
// order and draw with Src, whose antialiased coverage lerps toward the stronger
// mark; image tips carry transparency in their shader, so they take the maximum.
sk_sp<SkBlender> max_blender() {
  static const auto blender = runtime_blender("half4 main(half4 src, half4 dst) { return max(src, dst); }");
  return blender;
}
// Burnt Edges: the stroke layer composites over the canvas and darkens the paint
// under its partly covered edges by the stroke color (brush_burnt_channel).
sk_sp<SkBlender> burnt_blender(double amount, core::BrushBurntBlend mode) {
  static const auto effect = SkRuntimeEffect::MakeForBlender(SkString(R"(
    uniform half amount;
    uniform half mode;
    half4 main(half4 src, half4 dst) {
      half4 o = src + dst * (1 - src.a);
      if (dst.a <= 0 || src.a <= 0) return o;
      half w = amount * 4 * src.a * (1 - src.a) * dst.a;
      half3 u = clamp(dst.rgb / dst.a, 0, 1), p = clamp(src.rgb / src.a, 0, 1);
      half3 b = mode < 0.5 ? u * p : mode < 1.5 ? max(u + p - 1, half3(0))
          : 1 - min(half3(1), (1 - u) / max(p, half3(0.0001)));
      o.rgb = mix(o.rgb, b * o.a, w);
      return o;
    })")).effect;
  if (!effect) return nullptr;
  const std::array<float, 2> uniforms{static_cast<float>(std::clamp(amount, 0.0, 1.0)), static_cast<float>(mode)};
  return effect->makeBlender(SkData::MakeWithCopy(uniforms.data(), sizeof(uniforms)));
}

template<class Color>
void draw_mark_paths(SkCanvas& canvas, const geometry::BrushCoverage& coverage, BrushResource& resource,
                     const sk_sp<SkShader>& tip, SceneDrawMetrics& metrics, Color&& mark_color) {
  for (std::size_t i = 0; i < resource.paths.size(); ++i) {
    SkPaint paint;
    paint.setAntiAlias(artwork_antialias());
    const auto color = mark_color(i, paint);
    if (color.fA <= 0 || canvas.quickReject(resource.paths[i].getBounds())) continue;
    set_brush_color(paint, color);
    if (const auto& frame = coverage.marks[i].tip_frame; resource.contact && frame) {
      const auto origin = geometry::brush_tip_texture_origin(*coverage.tip_texture, coverage.marks[i].tip_texture_index);
      const auto matrix = SkMatrix::MakeAll(float(frame->a), float(frame->c), float(frame->tx-frame->a*origin.x-frame->c*origin.y),
          float(frame->b), float(frame->d), float(frame->ty-frame->b*origin.x-frame->d*origin.y), 0, 0, 1);
      paint.setShader(SkShaders::Blend(SkBlendMode::kModulate, resource.contact->makeWithLocalMatrix(matrix), paint.refShader()));
    } else if (tip && frame) {
      const auto& c = color;
      const auto matrix = SkMatrix::MakeAll(
          float(frame->a / coverage.tip_image.width), float(frame->c / coverage.tip_image.height), float(frame->tx),
          float(frame->b / coverage.tip_image.width), float(frame->d / coverage.tip_image.height), float(frame->ty), 0, 0, 1);
      paint.setShader(SkShaders::Blend(SkBlendMode::kModulate, tip->makeWithLocalMatrix(matrix),
          working_color_shader(core::Color{c.fR, c.fG, c.fB, c.fA, core::ColorSpace::linear_srgb})));
    }
    canvas.drawPath(resource.paths[i], paint);
    ++metrics.draw_calls;
  }
}

void draw_marks(SkCanvas& canvas, const core::EvaluatedAppearanceEntry& entry,
                BrushResource& resource, bool round_batch, SceneDrawMetrics& metrics) {
  const auto& coverage = *entry.brush_coverage;
  const bool image_tip = !coverage.tip_image.pixels.empty();
  if (coverage.tip_texture && !resource.contact) {
    resource.contact = brush_contact_shader(coverage);
    const auto& mask = *coverage.tip_texture;
    resource.contact_bytes = (mask.field.size()+(mask.layers.size()*2+1)*std::size_t(mask.frames)*4)*sizeof(float);
  }
  const auto rendering = coverage.rendering;
  // Build-up draws its marks as one ordered mesh. Round-tip glazes draw with Src, under
  // which a quad's transparent corners would replace the marks below: they stay paths.
  if (rendering == core::BrushRendering::build_up) {
    if (round_batch && !resource.contact && draw_brush_mesh(canvas, coverage, resource.colors, resource.mesh, metrics)) return;
    if (image_tip && draw_brush_image_mesh(canvas, coverage, resource.colors, resource.mesh, metrics, resource.contact)) return;
  }
  const bool intense = rendering == core::BrushRendering::intense_glaze;
  // Image-tip glazes take the maximum at each pixel, which ignores draw order, so
  // their marks draw as a few meshes of mutually non-overlapping marks instead of one
  // path per mark. Intense Glaze's flow pass is ordinary build-up: one ordered mesh.
  if (image_tip && rendering == core::BrushRendering::glaze &&
      draw_brush_image_mesh_groups(canvas, coverage, resource.colors, resource.glaze_meshes, metrics,
                                   resource.contact, max_blender())) return;
  if (image_tip && intense) {
    if (resource.flow_colors.empty())
      for (std::size_t i = 0; i < coverage.marks.size(); ++i) {
        const double cap = coverage.marks[i].cap;
        auto flow = resource.colors[i];
        flow.fA = cap > 1e-6 ? static_cast<float>(std::min(1.0, flow.fA / cap)) : 0.F;
        resource.flow_colors.push_back(flow);
        resource.cap_colors.push_back({1, 1, 1, static_cast<float>(std::clamp(cap, 0.0, 1.0))});
      }
    if (draw_brush_image_mesh(canvas, coverage, resource.flow_colors, resource.flow_mesh, metrics, resource.contact)) {
      SkPaint mask;
      mask.setBlendMode(SkBlendMode::kDstIn);
      const auto& b = coverage.bounds;
      const auto bounds = SkRect::MakeXYWH(float(b.x), float(b.y), float(b.width), float(b.height)).makeOutset(2, 2);
      canvas.saveLayer(&bounds, &mask);
      // Shares the flow pass's preconditions; only a failed upload leaves flow uncapped.
      (void)draw_brush_image_mesh_groups(canvas, coverage, resource.cap_colors, resource.glaze_meshes, metrics,
                                         resource.contact, max_blender());
      canvas.restore();
      return;
    }
  }
  prepare_paths(resource, coverage, metrics);
  // Without Ganesh meshes, image-tip marks shade their path with the tip image
  // mapped through the mark's frame, tinted by the mark color.
  const auto tip = image_tip ? brush_image_tip_shader(coverage.tip_image) : nullptr;
  // Intense Glaze: flow builds up first, then the strongest cap at each pixel
  // masks it (Dst In), so pressure-lowered opacity is a ceiling flow never passes.
  const auto glaze = [&](SkPaint& paint) {
    if (image_tip || resource.contact) paint.setBlender(max_blender());
    else paint.setBlendMode(SkBlendMode::kSrc);
  };
  for (int pass = 0; pass < (intense ? 2 : 1); ++pass) {
    const bool cap_pass = pass == 1;
    if (cap_pass) {
      SkPaint mask;
      mask.setBlendMode(SkBlendMode::kDstIn);
      const auto& b = coverage.bounds;
      const auto bounds = SkRect::MakeXYWH(float(b.x), float(b.y), float(b.width), float(b.height)).makeOutset(2, 2);
      canvas.saveLayer(&bounds, &mask);
    }
    draw_mark_paths(canvas, coverage, resource, tip, metrics, [&](std::size_t i, SkPaint& paint) {
      auto color = resource.colors[i];
      const double cap = coverage.marks[i].cap;
      if (cap_pass) color = {1, 1, 1, static_cast<float>(std::clamp(cap, 0.0, 1.0))};
      else if (intense) color.fA = cap > 1e-6 ? static_cast<float>(std::min(1.0, color.fA / cap)) : 0.F;
      if (rendering == core::BrushRendering::glaze || cap_pass) glaze(paint);
      return color;
    });
    if (cap_pass) canvas.restore();
  }
}

bool draw_cached_image(SkCanvas& canvas, const core::EvaluatedAppearanceEntry& entry,
                        BrushResource& resource, const SkPaint& composite,
                        bool round_batch, SceneDrawMetrics& metrics) {
  const auto device = canvas.getTotalMatrix();
  if (device.hasPerspective()) return false;
  const std::array<SkScalar, 4> linear{device.getScaleX(), device.getSkewX(),
                                      device.getSkewY(), device.getScaleY()};
  if (resource.image && resource.linear != linear) {
    resource.image.reset(); resource.image_bytes = 0;
  }
  if (!resource.image) {
    SkMatrix matrix;
    matrix.setAll(linear[0], linear[1], 0, linear[2], linear[3], 0, 0, 0, 1);
    const auto& local = entry.brush_coverage->bounds;
    SkRect bounds;
    matrix.mapRect(&bounds, SkRect::MakeXYWH(local.x, local.y, local.width, local.height));
    const double width = std::ceil(bounds.width()) + 5, height = std::ceil(bounds.height()) + 5;
    if (!bounds.isFinite() || width <= 0 || height <= 0 || width > 2048 || height > 2048 ||
        width * height * 8 > kImageBytes) return false;
    auto surface = canvas.makeSurface(working_info(static_cast<int>(width), static_cast<int>(height)));
    if (!surface) return false;
    // Match the current device-pixel phase on creation, avoiding an extra filter
    // blur when replacing the direct vector draw with its retained image.
    resource.origin = {
        std::floor(bounds.left() + device.getTranslateX()) - device.getTranslateX() - 2,
        std::floor(bounds.top() + device.getTranslateY()) - device.getTranslateY() - 2};
    matrix.setTranslateX(-resource.origin.x());
    matrix.setTranslateY(-resource.origin.y());
    auto* target = surface->getCanvas();
    target->clear(SK_ColorTRANSPARENT);
    target->setMatrix(matrix);
    draw_marks(*target, entry, resource, round_batch, metrics);
    mask_texture(*target, entry, resource);
    resource.image = surface->makeImageSnapshot();
    if (!resource.image) return false;
    resource.linear = linear;
    resource.image_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 8U;
  } else ++metrics.brush_cache_hits;
  // Translation is intentionally absent from the key: pan reuses the same pixels.
  canvas.save();
  canvas.resetMatrix();
  canvas.drawImage(resource.image, device.getTranslateX() + resource.origin.x(),
      device.getTranslateY() + resource.origin.y(), SkSamplingOptions(SkFilterMode::kLinear), &composite);
  canvas.restore();
  ++metrics.draw_calls;
  return true;
}

void enforce_budget(SceneDrawMetrics& metrics) {
  auto& entries = brush_cache().entries;
  std::size_t bytes{};
  for (auto it = entries.begin(); it != entries.end();) {
    if (it->owner.expired()) it = entries.erase(it);
    else { bytes += it->bytes(); ++it; }
  }
  while (!entries.empty() && (bytes > kCacheBytes || entries.size() > 32)) {
    bytes -= entries.back().bytes();
    entries.pop_back();
  }
  metrics.brush_cache_bytes = bytes;
}
}  // namespace

void clear_brush_cache() {
  brush_cache() = {};
  clear_brush_mesh_cache();
}

bool draw_brush(SkCanvas& canvas, const core::DrawItem& item,
                const core::EvaluatedAppearanceEntry& entry, SceneDrawMetrics& metrics) {
  if (!entry.brush_coverage) return false;
  const auto& bounds = entry.brush_coverage->bounds;
  const auto local_bounds = SkRect::MakeXYWH(bounds.x, bounds.y, bounds.width, bounds.height);
  if (entry.brush_coverage->marks.empty() || canvas.quickReject(local_bounds)) return true;
  if (brush_cache().context != canvas.recordingContext()) {
    clear_brush_cache();
    brush_cache().context = canvas.recordingContext();
  }
  const auto quality = entry.path_length_table ? entry.path_length_table->quality : core::EvaluationQuality::preview;
  // set_working_color stores RGB/alpha in a shader and leaves SkPaint white.
  // Mesh vertices and cache keys need the actual sampled stroke color instead.
  auto base = entry.color;
  if (entry.path_length_material && entry.path_length_material->mode == core::PathGradientMode::index) {
    const auto& material = *entry.path_length_material;
    base = geometry::to_document_color(core::sample_index_gradient(material.stops,
        item.member_index, item.member_count, core::gradient_ramp_window(material), material.index_spacing,
        material.reverse, material.extend, material.interpolation, material.longest_hue_route));
  }
  auto& resource = resources(entry, working_color(base), metrics);
  ++resource.draws;
  const bool round_batch = quality != core::EvaluationQuality::final && entry.brush_art.empty() &&
      !entry.brush_dual_enabled && entry.brush_behavior.get().textures.empty() &&
      entry.brush_tip == core::BrushTip::round && entry.brush_family != core::BrushFamily::art &&
      !geometry::uses_continuous_brush(entry);
  SkPaint composite;
  const auto& opacity_mapping=entry.brush_behavior.get().mappings[core::kBrushOpacityChannel];
  const double opacity=!opacity_mapping.active() ? entry.opacity : 1;
  composite.setAlphaf(static_cast<float>(opacity * (item.stale ? 0.55 : 1.0)));
  apply_blend_mode(composite, entry.blend_mode);
  // Burnt Edges blend the stroke's own layer over the canvas, as raster strokes do.
  const bool burnt = entry.brush_burnt_edges > 0 && entry.blend_mode == core::BlendMode::normal;
  if (burnt) if (auto blender = burnt_blender(entry.brush_burnt_edges, entry.brush_burnt_edges_blend)) composite.setBlender(std::move(blender));
  canvas.save();
  if (item.path && entry.stroke_alignment != core::StrokeAlignment::center)
    canvas.clipPath(cached_sk_path(item.path, metrics),
        entry.stroke_alignment == core::StrokeAlignment::inside ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
  // A changing Pencil preview gets one mesh submission, not a new offscreen
  // surface for every input frame. Retain pixels only after actual reuse.
  const bool cached = resource.draws > 1 && quality != core::EvaluationQuality::final &&
      entry.brush_coverage->marks.size() >= 8 &&
      draw_cached_image(canvas, entry, resource, composite, round_batch, metrics);
  const bool textured = entry.brush_coverage->texture != nullptr;
  if (!cached && entry.brush_coverage->marks.size() == 1 && !textured && !entry.brush_coverage->tip_texture &&
      entry.brush_coverage->tip_image.pixels.empty()) {
    prepare_paths(resource, *entry.brush_coverage, metrics);
    auto color = resource.colors.front();
    color.fA *= composite.getAlphaf();
    auto paint = composite;
    set_brush_color(paint, color);
    paint.setAntiAlias(artwork_antialias());
    canvas.drawPath(resource.paths.front(), paint);
    ++metrics.draw_calls;
  } else if (!cached) {
    const bool isolated = composite.getAlphaf() < 1 || entry.blend_mode != core::BlendMode::normal || textured || burnt ||
        entry.brush_coverage->rendering != core::BrushRendering::build_up;
    auto layer_bounds = local_bounds.makeOutset(2, 2);
    if (isolated) canvas.saveLayer(&layer_bounds, &composite);
    draw_marks(canvas, entry, resource, round_batch, metrics);
    mask_texture(canvas, entry, resource);
    if (isolated) canvas.restore();
  }
  canvas.restore();
  enforce_budget(metrics);
  return true;
}
}  // namespace vecto::renderer::detail
