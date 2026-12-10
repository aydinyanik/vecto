#pragma once
// Live Paint (docs/features/fill.md section 6): a group whose nested children are
// line art; the faces their centerlines enclose carry fills drawn under them.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_primitives.hpp"

#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// One side of one curve element of a source path: faces are identified by the
// boundary pieces around them, so a fill follows its face while the lines move.
struct LivePaintEdgeKey final {
  Uuid source;                  // the child object drawing the line
  std::uint32_t element{};      // index into its CanonicalPath elements
  bool reversed{};              // the face lies on the other side of the element
  friend auto operator<=>(const LivePaintEdgeKey& a, const LivePaintEdgeKey& b) noexcept {
    if (const auto order = a.source.text() <=> b.source.text(); order != 0) return order;
    if (const auto order = a.element <=> b.element; order != 0) return order;
    return a.reversed <=> b.reversed;
  }
  friend bool operator==(const LivePaintEdgeKey&, const LivePaintEdgeKey&) = default;
};

struct LivePaintFillIntent final {
  Uuid id;
  Color color{0, 0, 0, 255};         // animatable (live_paint.fill.<id>.color)
  std::vector<LivePaintEdgeKey> boundary;  // sorted, unique: the face it was made on
  double area{};                     // that face's area, which decides merges
  friend bool operator==(const LivePaintFillIntent&, const LivePaintFillIntent&) = default;
};

struct LivePaintIntent final {
  double gap{8};     // document units: open line ends this close join the nearest line
  double expand{0};  // document units: fills grow by this much under the lines
  std::vector<LivePaintFillIntent> fills;
  friend bool operator==(const LivePaintIntent&, const LivePaintIntent&) = default;
};

inline constexpr std::string_view kLivePaintGap = "live_paint.gap";
inline constexpr std::string_view kLivePaintExpand = "live_paint.expand";
inline constexpr double kLivePaintMaximumGap = 10000, kLivePaintMaximumExpand = 1000;
[[nodiscard]] inline std::string live_paint_fill_color_property(const Uuid& fill) {
  return "live_paint.fill." + fill.text() + ".color";
}

[[nodiscard]] inline bool valid_live_paint(const LivePaintIntent& value) noexcept {
  if (!std::isfinite(value.gap) || value.gap < 0 || value.gap > kLivePaintMaximumGap || !std::isfinite(value.expand) ||
      value.expand < 0 || value.expand > kLivePaintMaximumExpand)
    return false;
  for (const auto& fill : value.fills)
    if (!is_uuid_v7(fill.id.text()) || !std::isfinite(fill.area) || fill.area < 0) return false;
  return true;
}

// A line source in the Live Paint group's space.
struct LivePaintSource final {
  Uuid id;
  std::shared_ptr<const CanonicalPath> path;
  AffineTransform to_group;
  friend bool operator==(const LivePaintSource&, const LivePaintSource&) = default;
};

// Deduplicate repeated paint items while retaining distinct source placements.
struct LivePaintSourceHash final {
  [[nodiscard]] std::size_t operator()(const LivePaintSource&) const noexcept;
};

struct LivePaintFace final {
  std::shared_ptr<const CanonicalPath> path;  // outer loop and holes, even-odd
  double area{};
  std::vector<LivePaintEdgeKey> boundary;      // sorted, unique
};

struct LivePaintFaces final {
  std::vector<LivePaintFace> faces;
  std::string message;  // set when the arrangement was too large
};

// The bounded faces enclosed by the sources' centerlines. Open line ends within
// `gap` of another line are joined to its nearest point. Faces nested in a face
// are its holes.
[[nodiscard]] LivePaintFaces live_paint_faces(std::span<const LivePaintSource>, double gap, double tolerance = .25);
// The innermost face containing `point`.
[[nodiscard]] std::optional<std::size_t> live_paint_face_at(const LivePaintFaces&, Point point);
// For every face, the index of the fill it shows (or nothing). A fill keeps every
// face sharing at least half of its boundary or half of theirs: a split face
// keeps it on both parts; when faces merge, the closest match wins, then the
// larger fill.
[[nodiscard]] std::vector<std::optional<std::size_t>> match_live_paint_fills(std::span<const LivePaintFillIntent>,
                                                                             const LivePaintFaces&);

}  // namespace vecto::core
