#include "smart_pixel_selection_internal.hpp"
#include "graph_cut_segmentation.hpp"
#include "vecto/application/matte_segmentation.hpp"

#include <cmath>

namespace vecto::application {
namespace detail {

std::shared_ptr<const SmartSelectionImage> layer_image(const core::PaintLayerIntent& layer, core::PixelRect rect,
                                                       int extent, std::stop_token stop) {
  core::check_pixel_selection_work(rect, stop);
  auto image = std::make_shared<SmartSelectionImage>();
  image->domain = rect;
  if (rect.empty()) return image;
  const int factor = std::max(1, (std::max(rect.width, rect.height) + extent - 1) / extent);
  image->width = (rect.width + factor - 1) / factor;
  image->height = (rect.height + factor - 1) / factor;
  const auto cells = std::size_t(image->width) * std::size_t(image->height);
  std::vector<std::uint32_t> sums(cells * 3);
  // Bands of whole cell rows, so no two bands add into the same cell.
  for_each_layer_pixel_parallel(layer, rect, factor * std::max(1, 64 / factor), stop,
                                [&](int x, int y, const std::array<std::uint8_t, 4>& rgba) {
    const auto cell = std::size_t((y - rect.y) / factor) * std::size_t(image->width) + std::size_t((x - rect.x) / factor);
    for (std::size_t c = 0; c < 3; ++c) sums[cell * 3 + c] += unsigned(rgba[c]) * rgba[3] / 255U;
  });
  image->rgb.resize(cells * 3);
  for (int y = 0; y < image->height; ++y) {
    const int rows = std::min(factor, rect.height - y * factor);
    for (int x = 0; x < image->width; ++x) {
      const auto area = unsigned(std::min(factor, rect.width - x * factor) * rows);
      const auto cell = std::size_t(y) * std::size_t(image->width) + std::size_t(x);
      for (std::size_t c = 0; c < 3; ++c) image->rgb[cell * 3 + c] = std::uint8_t(sums[cell * 3 + c] / area);
    }
  }
  return image;
}

core::PixelMask signed_grid_mask(std::span<const float> grid, int width, int height, core::PixelRect rect,
                                 std::stop_token stop) {
  if (width <= 0 || height <= 0 || rect.empty() || grid.size() != std::size_t(width) * std::size_t(height)) return {};
  // The inside's cells, plus one cell for the bilinear transition.
  int gx0 = width, gy0 = height, gx1 = -1, gy1 = -1;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (grid[std::size_t(y) * std::size_t(width) + std::size_t(x)] <= 0) continue;
      gx0 = std::min(gx0, x);
      gy0 = std::min(gy0, y);
      gx1 = std::max(gx1, x);
      gy1 = std::max(gy1, y);
    }
  }
  if (gx1 < 0) return {};
  const double sx = double(rect.width) / width, sy = double(rect.height) / height;
  const int x0 = std::max(rect.x, rect.x + int(std::floor((gx0 - 1) * sx)));
  const int y0 = std::max(rect.y, rect.y + int(std::floor((gy0 - 1) * sy)));
  const int x1 = std::min(rect.x + rect.width, rect.x + int(std::ceil((gx1 + 2) * sx)));
  const int y1 = std::min(rect.y + rect.height, rect.y + int(std::ceil((gy1 + 2) * sy)));
  const core::PixelRect bounds{x0, y0, x1 - x0, y1 - y0};
  core::check_pixel_selection_work(bounds, stop);
  std::vector<std::uint8_t> coverage(std::size_t(bounds.width) * std::size_t(bounds.height));
  // Horizontal sample positions repeat on every row.
  std::vector<int> columns0(std::size_t(bounds.width)), columns1(std::size_t(bounds.width));
  std::vector<float> weights(std::size_t(bounds.width));
  for (int x = 0; x < bounds.width; ++x) {
    const double u = std::clamp((x + bounds.x - rect.x + .5) / sx - .5, 0.0, double(width - 1));
    columns0[std::size_t(x)] = int(u);
    columns1[std::size_t(x)] = std::min(int(u) + 1, width - 1);
    weights[std::size_t(x)] = float(u - int(u));
  }
  for (int y = 0; y < bounds.height; ++y) {
    if ((y & 63) == 0) core::check_pixel_selection_work(bounds, stop);
    const double v = std::clamp((y + bounds.y - rect.y + .5) / sy - .5, 0.0, double(height - 1));
    const int r0 = int(v), r1 = std::min(r0 + 1, height - 1);
    const float fy = float(v - r0);
    const float* row0 = grid.data() + std::size_t(r0) * std::size_t(width);
    const float* row1 = grid.data() + std::size_t(r1) * std::size_t(width);
    auto* out = coverage.data() + std::size_t(y) * std::size_t(bounds.width);
    for (int x = 0; x < bounds.width; ++x) {
      const auto c0 = std::size_t(columns0[std::size_t(x)]), c1 = std::size_t(columns1[std::size_t(x)]);
      const float fx = weights[std::size_t(x)];
      const float top = row0[c0] + (row0[c1] - row0[c0]) * fx;
      const float bottom = row1[c0] + (row1[c1] - row1[c0]) * fx;
      const float value = top + (bottom - top) * fy;
      out[x] = std::uint8_t(std::lround(std::clamp(.5f + 4 * value, 0.f, 1.f) * 255));
    }
  }
  return {bounds, std::move(coverage), stop};
}

}  // namespace detail

namespace {

// Layer pixels to the image's pixels.
MattePromptPoint image_point(const SmartSelectionImage& image, core::Point point, bool positive) {
  const auto& r = image.domain;
  return {float((point.x - r.x) * image.width / r.width), float((point.y - r.y) * image.height / r.height), positive};
}

MattePromptMask prompt_mask(const SmartSelectionImage& image, std::span<const MattePromptPoint> points,
                            std::optional<std::array<float, 4>> box, bool ai_disabled = false) {
  return segment_matte_prompts({image.width, image.height, image.rgb, points, box, ai_disabled, true});
}

SmartSelectionResult result_of(const MattePromptMask& mask, const SmartSelectionImage& image, std::stop_token stop) {
  return {detail::signed_grid_mask(mask.logits, mask.width, mask.height, image.domain, stop), mask.ai};
}

// How much a candidate looks like the main subject: confident, of a sensible
// size and not running along the image borders like a background does.
double subject_score(const MattePromptMask& mask) {
  if (mask.logits.empty()) return 0;
  std::size_t inside = 0, border = 0, border_inside = 0;
  for (int y = 0; y < mask.height; ++y) {
    for (int x = 0; x < mask.width; ++x) {
      const bool in = mask.logits[std::size_t(y) * std::size_t(mask.width) + std::size_t(x)] > 0;
      inside += in;
      if (x == 0 || y == 0 || x == mask.width - 1 || y == mask.height - 1) {
        ++border;
        border_inside += in;
      }
    }
  }
  const double area = double(inside) / double(mask.logits.size());
  const double touching = border ? double(border_inside) / double(border) : 0;
  // Larger is likelier the whole subject than one of its parts, up to a quarter
  // of the image; nearly everything is background.
  const double size = std::sqrt(std::clamp(area / .25, 0.0, 1.0)) * (area > .85 ? .1 : 1.0);
  // SAM rates whole objects low next to their parts, so confidence only breaks ties.
  const double clear = 1 - std::min(1.0, 2 * touching);
  return (.75 + .25 * std::max(0.0, double(mask.score))) * size * clear * clear;
}

// Select Subject without the model, at most this many cells on the long side.
constexpr int kSubjectCutExtent = 384;

// Select Subject without the model: a thin border band is background, and what
// differs clearly from every border color starts as the subject for a graph
// cut that settles its outline. Nothing distinct means no subject.
SmartSelectionResult color_subject(const SmartSelectionImage& image, std::stop_token stop) {
  const int factor = std::max(1, (std::max(image.width, image.height) + kSubjectCutExtent - 1) / kSubjectCutExtent);
  const int w = (image.width + factor - 1) / factor, h = (image.height + factor - 1) / factor;
  if (w < 4 || h < 4) return {};
  const auto cells = std::size_t(w) * std::size_t(h);
  std::vector<std::uint8_t> rgb(cells * 3);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      std::array<unsigned, 3> sum{};
      unsigned n = 0;
      for (int sy = y * factor; sy < std::min(image.height, (y + 1) * factor); ++sy) {
        for (int sx = x * factor; sx < std::min(image.width, (x + 1) * factor); ++sx) {
          const auto i = (std::size_t(sy) * std::size_t(image.width) + std::size_t(sx)) * 3;
          for (std::size_t c = 0; c < 3; ++c) sum[c] += image.rgb[i + c];
          ++n;
        }
      }
      for (std::size_t c = 0; c < 3; ++c)
        rgb[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3 + c] = std::uint8_t(sum[c] / std::max(1U, n));
    }
  }
  const int band = std::max(2, int(std::lround(std::max(w, h) * .03)));
  std::vector<std::uint8_t> keep(cells), remove(cells);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (x >= band && y >= band && x < w - band && y < h - band) continue;
      remove[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 255;
    }
  }
  const auto probable = detail::distinct_from_background(w, h, rgb, remove);
  const auto distinct = std::size_t(std::ranges::count(probable, std::uint8_t(255)));
  if (distinct < cells / 1000 + 1 || stop.stop_requested()) return {};
  const auto labels = detail::graph_cut_segment(w, h, rgb, keep, remove, 3, probable);
  std::vector<float> grid(cells);
  for (std::size_t i = 0; i < cells; ++i) grid[i] = labels[i] ? 1.f : -1.f;
  return {detail::signed_grid_mask(grid, w, h, image.domain, stop), false};
}

}  // namespace

std::shared_ptr<const SmartSelectionImage> smart_selection_image(const core::PaintLayerIntent& layer,
                                                                 core::PixelRect domain, std::stop_token stop) {
  return detail::layer_image(layer, domain, kMatteSegmentationExtent, stop);
}

SmartSelectionResult select_object_pixels(const SmartSelectionImage& image, const ObjectSelectionPrompt& prompt,
                                          std::stop_token stop) {
  if (image.rgb.empty() || (prompt.include.empty() && !prompt.box)) return {};
  std::vector<MattePromptPoint> points;
  for (const auto& point : prompt.include) points.push_back(image_point(image, point, true));
  for (const auto& point : prompt.exclude) points.push_back(image_point(image, point, false));
  std::optional<std::array<float, 4>> box;
  if (prompt.box) {
    const auto a = image_point(image, {prompt.box->x, prompt.box->y}, true);
    const auto b = image_point(image, {prompt.box->x + prompt.box->width, prompt.box->y + prompt.box->height}, true);
    box = std::array{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
  }
  if (stop.stop_requested()) return {};
  return result_of(prompt_mask(image, points, box), image, stop);
}

SmartSelectionResult select_subject_pixels(const SmartSelectionImage& image, std::stop_token stop) {
  if (image.rgb.empty()) return {};
  const float w = float(image.width), h = float(image.height);
  if (matte_segmentation_model_configured()) {
    // Single clicks over the middle of the image each propose the whole object
    // under them; the most subject-like proposal wins.
    std::vector<MattePromptPoint> candidates;
    for (const float fy : {.3f, .5f, .7f})
      for (const float fx : {.3f, .5f, .7f}) candidates.push_back({fx * w, fy * h, true});
    std::optional<MattePromptMask> best;
    double best_score = 0;
    for (const auto& candidate : candidates) {
      if (stop.stop_requested()) return {};
      auto mask = prompt_mask(image, std::span(&candidate, 1), std::nullopt);
      if (!mask.ai) break;  // the model failed: use the graph cut below
      const double score = subject_score(mask);
      if (!best || score > best_score) {
        best = std::move(mask);
        best_score = score;
      }
    }
    if (best && best->ai) return result_of(*best, image, stop);
  }
  return color_subject(image, stop);
}

}  // namespace vecto::application
