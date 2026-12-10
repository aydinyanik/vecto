#include "vecto/geometry/halftone_glyphs.hpp"
#include "vecto/text/text_bridge.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>
#include <numeric>
#include <utility>

namespace vecto::geometry {
namespace {
using core::CanonicalPath;
using core::PathVerb;
using core::Point;

constexpr float kShapeSize = 64.0f;

// Closed polylines of a path, cubic and quadratic segments sampled evenly.
std::vector<std::vector<Point>> polylines(const CanonicalPath& path) {
  constexpr int kSteps = 12;
  std::vector<std::vector<Point>> result;
  Point current{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        result.emplace_back();
        current = element.points[0];
        result.back().push_back(current);
        break;
      case PathVerb::line:
        if (result.empty()) result.emplace_back(1, current);
        current = element.points[0];
        result.back().push_back(current);
        break;
      case PathVerb::quadratic: {
        if (result.empty()) result.emplace_back(1, current);
        const auto start = current;
        for (int step = 1; step <= kSteps; ++step) {
          const double t = double(step) / kSteps, u = 1 - t;
          result.back().push_back({u * u * start.x + 2 * u * t * element.points[0].x + t * t * element.points[1].x,
                                   u * u * start.y + 2 * u * t * element.points[0].y + t * t * element.points[1].y});
        }
        current = element.points[1];
        break;
      }
      case PathVerb::cubic: {
        if (result.empty()) result.emplace_back(1, current);
        const auto start = current;
        const auto& p = element.points;
        for (int step = 1; step <= kSteps; ++step) {
          const double t = double(step) / kSteps, u = 1 - t;
          const double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
          result.back().push_back({a * start.x + b * p[0].x + c * p[1].x + d * p[2].x,
                                   a * start.y + b * p[0].y + c * p[1].y + d * p[2].y});
        }
        current = p[2];
        break;
      }
      case PathVerb::close:
        if (!result.empty() && !result.back().empty()) current = result.back().front();
        break;
    }
  }
  std::erase_if(result, [](const auto& line) { return line.size() < 3; });
  return result;
}

core::Rect polyline_bounds(const std::vector<std::vector<Point>>& lines) {
  double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (const auto& line : lines)
    for (const auto& point : line) {
      left = std::min(left, point.x);
      top = std::min(top, point.y);
      right = std::max(right, point.x);
      bottom = std::max(bottom, point.y);
    }
  if (!(left <= right)) return {};
  return {left, top, right - left, bottom - top};
}

CanonicalPath transformed(const CanonicalPath& source, double scale, double tx, double ty) {
  CanonicalPath path;
  path.fill_rule = source.fill_rule;
  path.elements = source.elements;
  for (auto& element : path.elements)
    for (auto& point : element.points) point = {point.x * scale + tx, point.y * scale + ty};
  path.bounds = polyline_bounds(polylines(path));
  return path;
}

struct CachedCharacters final {
  std::string characters, family, style;
  HalftoneCharacterGlyphs result;
};

HalftoneCharacterGlyphs shape_characters(std::string_view characters, std::string_view family, std::string_view style) {
  HalftoneCharacterGlyphs output;
  if (characters.empty()) return output;
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(characters.data());
  const auto count = vecto_text_grapheme_boundaries(bytes, characters.size(), nullptr, 0);
  if (count < 2) {
    output.warning = "Halftone characters are not valid text";
    return output;
  }
  std::vector<std::size_t> boundaries(count);
  (void)vecto_text_grapheme_boundaries(bytes, characters.size(), boundaries.data(), boundaries.size());
  const auto graphemes = std::min(boundaries.size() - 1, core::kHalftoneMaxGlyphs);
  if (boundaries.size() - 1 > core::kHalftoneMaxGlyphs)
    output.warning = "Halftone uses the first 64 characters";

  VectoTextShapeInput input{};
  input.abi_version = VECTO_TEXT_ABI_VERSION;
  input.utf8 = bytes;
  input.utf8_length = boundaries[graphemes];
  input.family_utf8 = reinterpret_cast<const std::uint8_t*>(family.data());
  input.family_length = family.size();
  input.style_utf8 = reinterpret_cast<const std::uint8_t*>(style.data());
  input.style_length = style.size();
  input.size = kShapeSize;
  input.weight = static_cast<float>(core::halftone_font_style_weight(style));
  input.stretch = 100;
  input.leading = 1.2f;
  // Document-local fonts plus installed system fonts, like Text objects in the editor.
  input.font_collection_mode = 1;
  VectoTextShapeResult shaped{};
  struct Owner final {
    VectoTextShapeResult& value;
    ~Owner() { vecto_text_shape_result_free(&value); }
  } owner{shaped};
  if (vecto_text_shape(&input, &shaped) || shaped.status) {
    output.warning = "Halftone characters could not be outlined in " + std::string(family);
    return output;
  }
  if (shaped.fallback_used) output.warning = "Halftone font " + std::string(family) + " is unavailable; a fallback font is used";

  double line_height = kShapeSize * 1.2;
  double middle = 0;
  if (shaped.line_count) {
    const auto& line = shaped.lines[0];
    const double ascent = std::abs(line.ascent), descent = std::abs(line.descent);
    if (ascent + descent > 1e-6) line_height = ascent + descent;
    middle = line.baseline - ascent + line_height / 2;
  }
  struct Cluster final {
    double left = INFINITY, right = -INFINITY;
    CanonicalPath path;
  };
  std::vector<Cluster> clusters(graphemes);
  const auto cluster_of = [&](std::uint32_t byte) {
    const auto found = std::upper_bound(boundaries.begin(), boundaries.begin() + graphemes + 1, std::size_t(byte));
    return std::size_t(std::max<std::ptrdiff_t>(0, found - boundaries.begin() - 1));
  };
  for (std::size_t index = 0; index < shaped.glyph_count; ++index) {
    const auto& glyph = shaped.glyphs[index];
    const auto cluster = cluster_of(glyph.byte_start);
    if (cluster >= graphemes) continue;
    auto& target = clusters[cluster];
    target.left = std::min(target.left, double(glyph.x));
    target.right = std::max(target.right, double(glyph.x + glyph.advance));
    for (auto command = glyph.command_start; command < glyph.command_end && command < shaped.command_count; ++command) {
      const auto& value = shaped.commands[command];
      const auto verb = value.verb == VECTO_TEXT_PATH_MOVE ? PathVerb::move
          : value.verb == VECTO_TEXT_PATH_LINE ? PathVerb::line
          : value.verb == VECTO_TEXT_PATH_CUBIC ? PathVerb::cubic : PathVerb::close;
      target.path.elements.push_back({verb, {{{value.x1, value.y1}, {value.x2, value.y2}, {value.x3, value.y3}}}});
    }
  }
  // One scale for every glyph keeps their relative sizes (ASCII density).
  double extent = line_height;
  for (const auto& cluster : clusters)
    if (cluster.right > cluster.left) extent = std::max(extent, cluster.right - cluster.left);
  const double scale = 1.0 / extent;
  output.glyphs.reserve(graphemes);
  for (auto& cluster : clusters) {
    HalftoneGlyph glyph;
    if (!cluster.path.elements.empty()) {
      const double center = cluster.right > cluster.left ? (cluster.left + cluster.right) / 2 : 0;
      auto path = transformed(cluster.path, scale, -center * scale, -middle * scale);
      glyph.coverage = halftone_glyph_coverage(path);
      glyph.path = std::make_shared<const CanonicalPath>(std::move(path));
    }
    output.glyphs.push_back(std::move(glyph));
  }
  return output;
}

// Crossings of the horizontal line `y` with a polyline set, with winding directions.
void row_crossings(const std::vector<std::vector<Point>>& lines, double y, std::vector<std::pair<double, int>>& out) {
  out.clear();
  for (const auto& line : lines)
    for (std::size_t index = 0; index < line.size(); ++index) {
      const auto& a = line[index];
      const auto& b = line[(index + 1) % line.size()];
      if ((a.y <= y) == (b.y <= y)) continue;
      const double x = a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x);
      out.emplace_back(x, b.y > a.y ? 1 : -1);
    }
  std::ranges::sort(out);
}
} // namespace

double halftone_glyph_coverage(const CanonicalPath& path) {
  const auto lines = polylines(path);
  if (lines.empty()) return 0;
  constexpr int kRows = 96;
  std::vector<std::pair<double, int>> crossings;
  double covered = 0;
  for (int row = 0; row < kRows; ++row) {
    const double y = -0.5 + (row + 0.5) / kRows;
    row_crossings(lines, y, crossings);
    int winding = 0;
    for (std::size_t index = 0; index + 1 < crossings.size(); ++index) {
      winding += crossings[index].second;
      const bool inside = path.fill_rule == core::FillRule::even_odd ? (index % 2 == 0) : winding != 0;
      if (!inside) continue;
      const double left = std::clamp(crossings[index].first, -0.5, 0.5);
      const double right = std::clamp(crossings[index + 1].first, -0.5, 0.5);
      covered += std::max(0.0, right - left);
    }
  }
  return std::clamp(covered / kRows, 0.0, 1.0);
}

HalftoneGlyph normalized_halftone_shape(const CanonicalPath& source) {
  const auto bounds = polyline_bounds(polylines(source));
  const double extent = std::max(bounds.width, bounds.height);
  if (!(extent > 1e-12)) return {};
  const double scale = 1.0 / extent;
  auto path = transformed(source, scale, -(bounds.x + bounds.width / 2) * scale, -(bounds.y + bounds.height / 2) * scale);
  HalftoneGlyph glyph;
  glyph.coverage = halftone_glyph_coverage(path);
  glyph.path = std::make_shared<const CanonicalPath>(std::move(path));
  return glyph;
}

HalftoneCharacterGlyphs halftone_character_glyphs(std::string_view characters, std::string_view family,
                                                  std::string_view style) {
  static std::mutex mutex;
  static std::list<CachedCharacters> cache;
  {
    std::scoped_lock lock(mutex);
    for (auto entry = cache.begin(); entry != cache.end(); ++entry)
      if (entry->characters == characters && entry->family == family && entry->style == style) {
        cache.splice(cache.begin(), cache, entry);
        return cache.front().result;
      }
  }
  auto result = shape_characters(characters, family, style);
  std::scoped_lock lock(mutex);
  cache.push_front({std::string(characters), std::string(family), std::string(style), result});
  if (cache.size() > 8) cache.pop_back();
  return result;
}

HalftoneGlyphSet make_halftone_glyph_set(std::vector<HalftoneGlyph> glyphs, core::HalftoneGlyphOrder order) {
  if (order == core::HalftoneGlyphOrder::density)
    std::ranges::stable_sort(glyphs, {}, &HalftoneGlyph::coverage);
  core::ContentHasher hasher;
  hasher << glyphs.size();
  for (const auto& glyph : glyphs) {
    const auto print = glyph.path ? core::path_fingerprint(*glyph.path) : core::ContentFingerprint{};
    hasher << print.low << print.high << glyph.coverage;
  }
  return {std::move(glyphs), hasher.finish()};
}

std::size_t halftone_glyph_index(std::size_t count, double tone, core::HalftoneGlyphFit fit, double pick,
                                 bool cycling, double cycle_pick) noexcept {
  if (count == 0) return 0;
  const auto pick_index = [&](double value) {
    return std::min(count - 1, std::size_t(std::clamp(value, 0.0, 1.0) * double(count)));
  };
  if (cycling) return pick_index(cycle_pick);
  if (fit == core::HalftoneGlyphFit::scale) return pick_index(pick);
  return std::min(count - 1, std::size_t(std::lround(std::clamp(tone, 0.0, 1.0) * double(count - 1))));
}
} // namespace vecto::geometry
