#include "skia_seamless_artboard.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::renderer::detail {
namespace {

// A content far larger than its page draws at most this many wrapped copies.
constexpr std::size_t kMaximumCopies = 64;
// Longest side, in pixels, of the page image Show Tile Repeats renders.
constexpr double kMaximumPageSide = 4096.0;

// Whole-page steps along one axis whose shifted interval [low, high) meets the page
// interval [-size / 2, size / 2).
std::pair<long, long> step_range(double low, double high, double size, bool repeats) noexcept {
  if (!repeats || !(size > 0.0)) return {0, 0};
  return {static_cast<long>(std::ceil((-size * .5 - high) / size)),
          static_cast<long>(std::floor((size * .5 - low) / size))};
}

core::Point linear(const core::AffineTransform& m, core::Point v) noexcept {
  return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y};
}

// The page of a seamless board rendered on its own at about the canvas's device
// scale, so its edges fall on whole pixels. Longer sides than kMaximumPageSide
// render at a lower scale; this view is a preview. Null without an offscreen
// surface (a recording or raster-less canvas).
sk_sp<SkImage> render_page(SkCanvas& canvas, const core::Rect& page,
                           const std::function<void(SkCanvas&)>& draw_artwork) {
  const auto device = canvas.getLocalToDeviceAs3x3();
  const double scale = std::max(std::hypot(device.getScaleX(), device.getSkewY()),
                                std::hypot(device.getSkewX(), device.getScaleY()));
  if (!(scale > 0.0) || !std::isfinite(scale)) return nullptr;
  const double fit = std::min(1.0, kMaximumPageSide / (std::max(page.width, page.height) * scale));
  const int width = std::max(1, static_cast<int>(std::lround(page.width * scale * fit)));
  const int height = std::max(1, static_cast<int>(std::lround(page.height * scale * fit)));
  auto surface = canvas.makeSurface(canvas.imageInfo().makeWH(width, height).makeAlphaType(kPremul_SkAlphaType));
  if (!surface) return nullptr;
  auto& target = *surface->getCanvas();
  target.clear(SK_ColorTRANSPARENT);
  target.scale(static_cast<float>(width / page.width), static_cast<float>(height / page.height));
  target.translate(static_cast<float>(-page.x), static_cast<float>(-page.y));
  target.clipRect(SkRect::MakeXYWH(static_cast<float>(page.x), static_cast<float>(page.y),
                                   static_cast<float>(page.width), static_cast<float>(page.height)));
  draw_artwork(target);
  return surface->makeImageSnapshot();
}

}  // namespace

bool scene_has_seamless_board(const core::EvaluatedScene& scene) noexcept {
  return std::ranges::any_of(scene.artboards, [](const core::EvaluatedArtboard& board) {
    return board.seamless != core::ArtboardSeamless::off;
  });
}

bool seamless_artboard_active() noexcept {
  const auto* area = active_wrap_area();
  return area && area->artboard;
}

std::vector<core::Point> seamless_copy_offsets(const WrapArea& area, const core::DrawItem& item,
                                               const core::AffineTransform& canvas_from_world) {
  std::vector<core::Point> offsets;
  // Unknown extents cannot tell which edges the item reaches.
  if (item.visual_bounds.empty()) return offsets;
  const auto to_area = core::inverse(area.area_to_world);
  if (!to_area) return offsets;
  const auto bounds = core::transformed_bounds(item.visual_bounds, *to_area);
  const auto [first_x, last_x] = step_range(bounds.x, bounds.x + bounds.width, area.width, area.horizontal);
  const auto [first_y, last_y] = step_range(bounds.y, bounds.y + bounds.height, area.height, area.vertical);
  for (long j = first_y; j <= last_y; ++j) {
    for (long i = first_x; i <= last_x; ++i) {
      if (i == 0 && j == 0) continue;
      if (offsets.size() >= kMaximumCopies) return offsets;
      const core::Point step{double(i) * area.width, double(j) * area.height};
      offsets.push_back(linear(canvas_from_world, linear(area.area_to_world, step)));
    }
  }
  return offsets;
}

std::optional<std::optional<WrapArea>> board_wrap_scope(const core::EvaluatedArtboard& board) {
  using Scope = std::optional<std::optional<WrapArea>>;
  if (auto area = artboard_wrap_area(board)) return Scope{std::in_place, std::move(area)};
  if (seamless_artboard_active()) return Scope{std::in_place};
  return std::nullopt;
}

bool draw_tile_repeats(SkCanvas& canvas, const core::EvaluatedArtboard& board, const SkRect& board_bounds,
                       const std::function<void(SkCanvas&)>& draw_artwork) {
  const auto area = artboard_wrap_area(board);
  if (!area) return false;
  const auto page = board.seamless_page.empty() ? core::Rect{0.0, 0.0, board.width, board.height}
                                                : board.seamless_page;
  if (!(page.width > 0.0) || !(page.height > 0.0)) return false;
  const int reach_x = area->horizontal ? 1 : 0;
  const int reach_y = area->vertical ? 1 : 0;
  const auto page_rect = SkRect::MakeXYWH(static_cast<float>(page.x), static_cast<float>(page.y),
                                          static_cast<float>(page.width), static_cast<float>(page.height));
  // The page and the tiles around it on the repeating axes.
  const auto region = page_rect.makeOutset(static_cast<float>(reach_x * page.width),
                                           static_cast<float>(reach_y * page.height));
  if (auto image = render_page(canvas, page, draw_artwork)) {
    // Whole pixels per page: the image maps exactly onto the page rectangle.
    const auto local = SkMatrix::Translate(page_rect.x(), page_rect.y()) *
                       SkMatrix::Scale(page_rect.width() / static_cast<float>(image->width()),
                                       page_rect.height() / static_cast<float>(image->height()));
    SkPaint paint;
    paint.setShader(image->makeShader(area->horizontal ? SkTileMode::kRepeat : SkTileMode::kDecal,
                                      area->vertical ? SkTileMode::kRepeat : SkTileMode::kDecal,
                                      SkSamplingOptions(SkFilterMode::kLinear), &local));
    // One draw covers the board and its tiles, so no edge between them is drawn twice.
    auto covered = region;
    covered.join(board_bounds);
    canvas.drawRect(covered, paint);
    return true;
  }
  for (int j = -reach_y; j <= reach_y; ++j) {
    for (int i = -reach_x; i <= reach_x; ++i) {
      if (i == 0 && j == 0) continue;
      const auto dx = static_cast<float>(i * page.width);
      const auto dy = static_cast<float>(j * page.height);
      const auto tile = page_rect.makeOffset(dx, dy);
      canvas.save();
      canvas.clipRect(tile, false);
      canvas.translate(dx, dy);
      draw_artwork(canvas);
      canvas.restore();
    }
  }
  return false;
}

}  // namespace vecto::renderer::detail
