#include "skia_fx_stage_preview.hpp"
#include "canvas_background_palette.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cstdio>

namespace vecto::renderer {
namespace {
sk_sp<SkRuntimeEffect> program(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "FX stage difference shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest));
}
// GPU max of |A - B| over every pixel and channel: 4x4 cells per pass down to
// one pixel, so the auto gain never reads pixels back to the CPU.
sk_sp<SkImage> difference_peak(SkCanvas& canvas, const sk_sp<SkImage>& a, const sk_sp<SkImage>& b) {
  static const auto runtime = program(R"(
    uniform shader a; uniform shader b; uniform shader image;
    uniform float2 extent; uniform int first;
    float4 main(float2 p) {
      float high = 0;
      for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
        float2 cell = floor(p) * 4 + float2(x, y);
        if (cell.x >= extent.x || cell.y >= extent.y) continue;
        float2 q = cell + .5;
        if (first != 0) {
          float3 d = abs(float3(a.eval(q).rgb) - float3(b.eval(q).rgb));
          high = max(high, max(d.r, max(d.g, d.b)));
        } else {
          high = max(high, float(image.eval(q).r));
        }
      }
      return float4(high, 0, 0, 1);
    }
  )");
  if (!runtime) return {};
  sk_sp<SkImage> current;
  int width = a->width();
  int height = a->height();
  do {
    SkRuntimeEffectBuilder builder(runtime);
    builder.child("a") = raw(a);
    builder.child("b") = raw(b);
    builder.child("image") = raw(current ? current : a);
    builder.uniform("extent") = SkV2{float(width), float(height)};
    builder.uniform("first") = int(!current);
    auto surface = canvas.makeSurface(working_surface_info((width + 3) / 4, (height + 3) / 4));
    if (!surface) return {};
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(builder.makeShader());
    surface->getCanvas()->drawPaint(paint);
    current = surface->makeImageSnapshot();
    width = current->width();
    height = current->height();
  } while (width > 1 || height > 1);
  return current;
}
class FxStageFrame final : public CanvasPreview {
 public:
  FxStageFrame(std::shared_ptr<const core::EvaluatedScene> a, std::shared_ptr<const core::EvaluatedScene> b,
               core::Rect frame, core::CanvasCamera camera, const CanvasOverlay& appearance, int mode,
               FxStageWipe wipe)
      : a_(*a), b_(b ? std::optional{*b} : std::nullopt), camera_(camera), mode_(mode), wipe_(wipe) {
    // Both stages use the document's existing frame, never their individual bounds.
    a_.artboard_bounds = frame; a_.full_redraw = true;
    if (b_) { b_->artboard_bounds = frame; b_->full_redraw = true; }
    background_.transparency_background = appearance.transparency_background;
    background_.background_palette = appearance.background_palette;
    background_.light_workspace_background = appearance.light_workspace_background;
    background_.show_overlays = false;
    palette_ = appearance.background_palette;
  }
  void draw(SkCanvas& canvas, std::uint32_t width, std::uint32_t height, double device_scale) const override {
    const auto render = [&](const core::EvaluatedScene& scene, const SkPath* clip, SkClipOp op) {
      SkAutoCanvasRestore saved(&canvas, true);
      if (clip) canvas.clipPath(*clip, op, true);
      (void)draw_evaluated_scene(canvas, scene, width, height, camera_,
          double(width) / device_scale, double(height) / device_scale, device_scale,
          nullptr, nullptr, &background_, false);
    };
    if (!b_ || mode_ == 0) { render(a_, nullptr, SkClipOp::kIntersect); return; }
    if (mode_ == 2) { render(*b_, nullptr, SkClipOp::kIntersect); return; }
    if (mode_ == 3 || mode_ == 4) {
      if (!draw_difference(canvas, width, height, device_scale, mode_ == 4)) render(a_, nullptr, SkClipOp::kIntersect);
      return;
    }

    const SkPoint start{float(wipe_.start.x * width), float(wipe_.start.y * height)};
    const SkPoint end{float(wipe_.end.x * width), float(wipe_.end.y * height)};
    SkVector direction = end - start;
    if (!direction.normalize()) direction = {0, 1};
    // Points to A: screen-left of a downward start -> end line in y-down space.
    const SkVector normal{-direction.fY, direction.fX};
    // Far enough to leave the canvas in every direction from any on-canvas point.
    const float reach = 2.f * float(width + height);
    const auto far_start = start - direction * reach;
    const auto far_end = start + direction * reach;
    SkPathBuilder builder;
    builder.moveTo(far_start);
    builder.lineTo(far_end);
    builder.lineTo(far_end + normal * reach);
    builder.lineTo(far_start + normal * reach);
    builder.close();
    const auto a_side = builder.detach();
    render(a_, &a_side, SkClipOp::kIntersect);
    render(*b_, &a_side, SkClipOp::kDifference);

    // The divider is drawn with the frame, so dragging it costs no extra surface.
    const auto scale = float(device_scale);
    SkPaint line;
    line.setAntiAlias(true);
    line.setStyle(SkPaint::kStroke_Style);
    line.setStrokeWidth(2.f * scale);
    line.setColor4f(sk_color(palette_.fx_wipe_line));
    canvas.drawLine(far_start, far_end, line);
    SkPaint handle;
    handle.setAntiAlias(true);
    handle.setColor4f(sk_color(palette_.fx_wipe_handle));
    for (const auto point : {start, end}) canvas.drawCircle(point, 6.f * scale, handle);
  }
 private:
  // |A - B| in the working space, scaled so the largest difference reaches 1.
  // Signed shows A - B around mid-grey: brighter where A is higher, darker where B is.
  bool draw_difference(SkCanvas& canvas, std::uint32_t width, std::uint32_t height, double device_scale,
                       bool signed_difference) const {
    const auto stage = [&](const core::EvaluatedScene& scene) -> sk_sp<SkImage> {
      auto surface = canvas.makeSurface(working_surface_info(int(width), int(height)));
      if (!surface) return {};
      (void)draw_evaluated_scene(*surface->getCanvas(), scene, width, height, camera_,
          double(width) / device_scale, double(height) / device_scale, device_scale,
          nullptr, nullptr, &background_, false);
      return surface->makeImageSnapshot();
    };
    const auto a = stage(a_);
    const auto b = stage(*b_);
    if (!a || !b) return false;
    const auto peak = difference_peak(canvas, a, b);
    if (!peak) return false;
    // The gain cap keeps near-identical stages from turning float rounding into an image.
    static const auto runtime = program(R"(
      uniform shader a; uniform shader b; uniform shader peak; uniform int signedDifference;
      float4 main(float2 p) {
        float high = float(peak.eval(float2(.5)).r);
        float gain = high > 0 ? min(256.0, 1.0 / high) : 1.0;
        float3 d = (float3(a.eval(p).rgb) - float3(b.eval(p).rgb)) * gain;
        return float4(signedDifference != 0 ? .5 + .5 * d : abs(d), 1);
      }
    )");
    if (!runtime) return false;
    SkRuntimeEffectBuilder builder(runtime);
    builder.child("a") = raw(a);
    builder.child("b") = raw(b);
    builder.child("peak") = raw(peak);
    builder.uniform("signedDifference") = int(signed_difference);
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(builder.makeShader());
    canvas.drawRect(SkRect::MakeIWH(int(width), int(height)), paint);
    return true;
  }
  core::EvaluatedScene a_;
  std::optional<core::EvaluatedScene> b_;
  core::CanvasCamera camera_;
  CanvasOverlay background_;
  CanvasBackgroundPalette palette_;
  int mode_;
  FxStageWipe wipe_;
};
}
std::shared_ptr<const CanvasPreview> make_fx_stage_preview(
    std::shared_ptr<const core::EvaluatedScene> a, std::shared_ptr<const core::EvaluatedScene> b,
    core::Rect frame, core::CanvasCamera camera, const CanvasOverlay& appearance, int mode, FxStageWipe wipe) {
  return std::make_shared<FxStageFrame>(std::move(a), std::move(b), frame, camera, appearance, mode, wipe);
}
}
