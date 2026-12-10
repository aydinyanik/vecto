#include "vecto/platform/environment.hpp"
#include "skia_tracking_overlay.hpp"
#include "skia_solve_cloud_overlay.hpp"
#include "skia_solve_residual_overlay.hpp"
#include "canvas_background_palette.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkImage.h"
#include "include/core/SkRSXform.h"
#include "include/core/SkSurface.h"
#include "include/core/SkColorSpace.h"
#include <array>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <vector>
namespace vecto::renderer {
namespace {
core::Color state_color(const CanvasBackgroundPalette& palette, TrackingMarkerState state) {
  switch (state) {
    case TrackingMarkerState::lost: return palette.tracking_lost;
    case TrackingMarkerState::older: return palette.tracking_older;
    case TrackingMarkerState::disabled: { auto color = palette.tracking_point; color.alpha = .42; return color; }
    case TrackingMarkerState::excluded: { auto color = palette.tracking_point; color.alpha = .3; return color; }
    case TrackingMarkerState::tracked: break;
  }
  return palette.tracking_point;
}
TrackingMarkerState marker_state(const TrackingMarker& marker) {
  return marker.lost ? TrackingMarkerState::lost : marker.excluded ? TrackingMarkerState::excluded :
      marker.disabled ? TrackingMarkerState::disabled : marker.older ? TrackingMarkerState::older : TrackingMarkerState::tracked;
}
constexpr int kStates = 5;
} // namespace
void draw_tracking_overlay(SkCanvas& canvas, const TrackingOverlay& overlay,
    const core::CanvasProjection& projection, const CanvasBackgroundPalette& palette, double scale) {
  release_solve_residual_caches(); // a closed document's or deleted tracker's residual copies go with it
  if (overlay.empty()) return;
  // VECTO_TRACKING_PROFILE: CPU time recording the marker draw (GPU work is asynchronous).
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  struct Timing final {
    std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    std::size_t markers{};
    ~Timing() {
      static double total{}, worst{}; static int frames{};
      const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
      total += ms; worst = std::max(worst, ms);
      if (++frames == 120) { std::fprintf(stderr, "tracking overlay draw: %zu markers, mean %.3f ms, max %.3f ms\n", markers, total / frames, worst); total = worst = 0; frames = 0; }
    }
  };
  std::optional<Timing> timing;
  if (profile) timing.emplace().markers = overlay.points.size() + overlay.markers.size();
  // The camera solve's landmarks lie under the markers: open rings, so a feature's marker sits inside
  // its landmark's ring and neither hides the other.
  // The residual heat and lines (TRACK-004 T4c) lie under the cloud.
  if (overlay.residuals) draw_solve_residuals(canvas, *overlay.residuals, overlay.residual_view, palette, scale);
  if (overlay.cloud) draw_point_cloud(canvas, *overlay.cloud, overlay.cloud_view, palette, scale);
  const auto device = [&](core::Point p) {
    const auto q = projection.world_to_physical(p); return SkPoint::Make(float(q.x), float(q.y));
  };
  SkPaint paint; paint.setAntiAlias(true); paint.setStyle(SkPaint::kStroke_Style);
  // Level of detail: dots from contiguous arrays as atlas sprites, two batched draws
  // (all halos, then all dots) however many markers.
  if (!overlay.points.empty()) {
    struct Atlas final {
      std::array<core::Color, kStates + 2> colors{}; double scale{}; sk_sp<SkColorSpace> space; sk_sp<SkImage> image; float cell{}, ring{};
    };
    thread_local Atlas atlas;
    const std::array<core::Color, kStates + 2> colors{state_color(palette, TrackingMarkerState::tracked), state_color(palette, TrackingMarkerState::lost),
        state_color(palette, TrackingMarkerState::older), state_color(palette, TrackingMarkerState::disabled),
        state_color(palette, TrackingMarkerState::excluded), palette.tracking_backing, palette.tracking_point};
    const auto space = canvas.imageInfo().refColorSpace();
    if (!atlas.image || atlas.colors != colors || atlas.scale != scale || !SkColorSpace::Equals(atlas.space.get(), space.get())) {
      // Small cells for the dots and their halo, one larger cell for the selection ring.
      atlas.cell = std::ceil(float(6 * scale)) + 2; atlas.ring = std::ceil(float(11 * scale)) + 2;
      auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(int(atlas.cell * (kStates + 1) + atlas.ring), int(atlas.ring), space));
      if (!surface) return;
      surface->getCanvas()->clear(SK_ColorTRANSPARENT);
      SkPaint dot; dot.setAntiAlias(true);
      for (int i = 0; i <= kStates; ++i) {
        dot.setColor4f(sk_color(colors[std::size_t(i)]));
        surface->getCanvas()->drawCircle(atlas.cell * (float(i) + .5f), atlas.cell * .5f, float((i == kStates ? 2.75 : 1.5) * scale), dot);
      }
      // Selection ring: dark halo under a bright ring around the dot.
      SkPaint ring; ring.setAntiAlias(true); ring.setStyle(SkPaint::kStroke_Style);
      const auto center = SkPoint::Make(atlas.cell * float(kStates + 1) + atlas.ring * .5f, atlas.ring * .5f);
      ring.setStrokeWidth(float(3 * scale)); ring.setColor4f(sk_color(palette.tracking_backing));
      surface->getCanvas()->drawCircle(center, float(4.5 * scale), ring);
      ring.setStrokeWidth(float(1.5 * scale)); ring.setColor4f(sk_color(palette.tracking_point));
      surface->getCanvas()->drawCircle(center, float(4.5 * scale), ring);
      atlas.image = surface->makeImageSnapshot(); atlas.colors = colors; atlas.scale = scale; atlas.space = space;
    }
    thread_local std::vector<SkRSXform> xforms;
    thread_local std::vector<SkRect> halos, dots;
    xforms.clear(); halos.clear(); dots.clear();
    const auto half = atlas.cell * .5f;
    for (std::size_t i = 0; i < overlay.points.size(); ++i) {
      const auto p = device(overlay.points[i]);
      xforms.push_back(SkRSXform::Make(1, 0, p.x() - half, p.y() - half));
      halos.push_back(SkRect::MakeXYWH(atlas.cell * kStates, 0, atlas.cell, atlas.cell));
      dots.push_back(SkRect::MakeXYWH(atlas.cell * float(static_cast<int>(overlay.states[i])), 0, atlas.cell, atlas.cell));
    }
    const SkSamplingOptions sampling(SkFilterMode::kNearest);
    canvas.drawAtlas(atlas.image.get(), xforms, halos, {}, SkBlendMode::kSrcOver, sampling, nullptr, nullptr);
    canvas.drawAtlas(atlas.image.get(), xforms, dots, {}, SkBlendMode::kSrcOver, sampling, nullptr, nullptr);
    if (!overlay.selected_points.empty()) {
      xforms.clear(); halos.clear();
      for (const auto& point : overlay.selected_points) {
        const auto p = device(point);
        xforms.push_back(SkRSXform::Make(1, 0, p.x() - atlas.ring * .5f, p.y() - atlas.ring * .5f));
        halos.push_back(SkRect::MakeXYWH(atlas.cell * (kStates + 1), 0, atlas.ring, atlas.ring));
      }
      canvas.drawAtlas(atlas.image.get(), xforms, halos, {}, SkBlendMode::kSrcOver, sampling, nullptr, nullptr);
    }
  }
  draw_tracking_surfaces(canvas, overlay, projection, palette, scale);
  if (overlay.markers.empty()) return;
  // Full markers: a thick dark halo under a bright theme-hued stroke keeps them legible on
  // textured footage. Loss and excluded frames also differ by shape. Every marker draws from its
  // own small paths: paths gathering all markers span the frame, which is too large for Ganesh's
  // GPU path atlas, so they were rasterized on the CPU (SoftwarePathRenderer, ~1 ms for 32 markers).
  SkPathBuilder path, leader, handles, badges, glyphs, locks;
  for (const auto& marker : overlay.markers) {
    const auto state = marker_state(marker);
    const auto quad = [&](const std::array<core::Point, 4>& box, bool dashed) {
      for (std::size_t i = 0; i < 4; ++i) {
        const auto a = device(box[i]), b = device(box[(i + 1) % 4]);
        if (!dashed) { path.moveTo(a); path.lineTo(b); continue; }
        const auto delta = b - a;
        for (int dash = 0; dash < 8; dash += 2) { path.moveTo(a + delta * (float(dash) / 8)); path.lineTo(a + delta * (float(dash + 1) / 8)); }
      }
    };
    // Excluded (Enabled off): a dashed pattern box and no crosshair. A surface's quad is drawn
    // with the surfaces; its marker is the centre symbol only.
    if (!marker.surface) {
      quad(marker.pattern, marker.excluded);
      if (marker.selected) quad(marker.search, marker.older || marker.excluded);
    }
    const auto p = device(marker.center); const auto r = float((marker.selected ? 4 : 3) * scale);
    if (marker.excluded) {
      path.addCircle(p.x(), p.y(), float(1.2 * scale));
    } else if (marker.lost) {
      path.moveTo(p.x() - r, p.y() - r); path.lineTo(p.x() + r, p.y() + r);
      path.moveTo(p.x() - r, p.y() + r); path.lineTo(p.x() + r, p.y() - r);
    } else {
      path.moveTo(p.x() - r, p.y()); path.lineTo(p.x() + r, p.y());
      path.moveTo(p.x(), p.y() - r); path.lineTo(p.x(), p.y() + r);
    }
    // Attach point: a diamond, joined to the tracked center by a leader when offset.
    if (marker.attached || marker.handles) {
      const auto a = device(marker.attach); const auto d = float(4.5 * scale);
      path.moveTo(a.x(), a.y() - d); path.lineTo(a.x() + d, a.y()); path.lineTo(a.x(), a.y() + d); path.lineTo(a.x() - d, a.y()); path.close();
      if (marker.attached) { leader.moveTo(p); leader.lineTo(a); }
    }
    // Edge handles: a small square at the middle of every pattern and search box edge, where
    // it does not crowd the crosshair (kTrackingHandleMinOffset, also the hit test's rule).
    if (marker.handles && !marker.surface)
      for (const auto* box : {&marker.pattern, &marker.search})
        for (std::size_t i = 0; i < 4; ++i) {
          const auto m = device({((*box)[i].x + (*box)[(i + 1) % 4].x) / 2, ((*box)[i].y + (*box)[(i + 1) % 4].y) / 2});
          if (SkPoint::Distance(m, p) < float(kTrackingHandleMinOffset * scale)) continue;
          const auto h = float(kTrackingHandleHalf * scale);
          handles.addRect(SkRect::MakeLTRB(m.x() - h, m.y() - h, m.x() + h, m.y() + h));
        }
    // Locked and selected: a small padlock beyond the pattern's top-left corner.
    if (marker.locked && marker.selected) {
      const auto corner = device(marker.pattern[0]);
      const auto u = float(scale);
      const auto x = corner.x() - 13 * u, y = corner.y() - 12 * u;
      locks.addRect(SkRect::MakeXYWH(x, y + 4 * u, 8 * u, 6 * u));
      locks.moveTo(x + 2 * u, y + 4 * u); locks.lineTo(x + 2 * u, y + 2 * u);
      locks.arcTo(SkRect::MakeXYWH(x + 2 * u, y, 4 * u, 4 * u), 180, 180, false);
      locks.lineTo(x + 6 * u, y + 4 * u);
    }
    // Loss badge beyond the pattern's top-right corner: a filled disc with an exclamation mark.
    if (marker.badge) {
      const auto corner = device(marker.pattern[1]);
      const auto c = SkPoint::Make(corner.x() + float(kTrackingBadgeOffset * scale), corner.y() - float(kTrackingBadgeOffset * scale));
      const auto radius = float(kTrackingBadgeRadius * scale);
      badges.addCircle(c.x(), c.y(), radius);
      glyphs.moveTo(c.x(), c.y() - radius * .55f); glyphs.lineTo(c.x(), c.y() + radius * .1f);
      glyphs.moveTo(c.x(), c.y() + radius * .42f); glyphs.lineTo(c.x(), c.y() + radius * .48f);
    }
    const auto built = path.detach(), leader_path = leader.detach();
    for (int pass = 0; pass < 2; ++pass) {
      const auto color = sk_color(pass ? state_color(palette, state) : palette.tracking_backing);
      paint.setColor4f(color);
      if (!leader_path.isEmpty()) { paint.setStrokeWidth(float((pass ? 1.0 : 3.0) * scale)); canvas.drawPath(leader_path, paint); }
      if (!built.isEmpty()) { paint.setStrokeWidth(float((pass ? 2.0 : 4.75) * scale)); canvas.drawPath(built, paint); }
    }
    const auto handle_path = handles.detach();
    if (!handle_path.isEmpty()) {
      SkPaint fill; fill.setAntiAlias(true);
      fill.setStyle(SkPaint::kStroke_Style); fill.setStrokeWidth(float(2.5 * scale)); fill.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(handle_path, fill);
      fill.setStyle(SkPaint::kFill_Style); fill.setColor4f(sk_color(palette.tracking_point));
      canvas.drawPath(handle_path, fill);
    }
    const auto lock_path = locks.detach();
    if (!lock_path.isEmpty()) {
      SkPaint stroke; stroke.setAntiAlias(true); stroke.setStyle(SkPaint::kStroke_Style);
      stroke.setStrokeWidth(float(3 * scale)); stroke.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(lock_path, stroke);
      stroke.setStrokeWidth(float(1.4 * scale)); stroke.setColor4f(sk_color(palette.tracking_point));
      canvas.drawPath(lock_path, stroke);
    }
    const auto badge_path = badges.detach();
    if (!badge_path.isEmpty()) {
      SkPaint fill; fill.setAntiAlias(true);
      fill.setStyle(SkPaint::kStroke_Style); fill.setStrokeWidth(float(2.5 * scale)); fill.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(badge_path, fill);
      fill.setStyle(SkPaint::kFill_Style); fill.setColor4f(sk_color(palette.tracking_lost));
      canvas.drawPath(badge_path, fill);
      fill.setStyle(SkPaint::kStroke_Style); fill.setStrokeWidth(float(1.6 * scale)); fill.setStrokeCap(SkPaint::kRound_Cap);
      fill.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(glyphs.detach(), fill);
    }
  }
}
} // namespace vecto::renderer
