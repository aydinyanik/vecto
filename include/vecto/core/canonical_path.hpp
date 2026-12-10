#pragma once

#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/selection_set.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace vecto::core {

enum class PathVerb : std::uint8_t { move, line, quadratic, cubic, close };
enum class FillRule : std::uint8_t { non_zero, even_odd };

struct PathElement final {
  PathVerb verb{};
  std::array<Point, 3> points{};
  friend bool operator==(const PathElement&, const PathElement&) = default;
};

struct CanonicalPath;

// Disposable endpoint provenance lets membership change without rebuilding
// cached authored-curve geometry, including evaluated live corners.
struct PointAnchorSource final {
  Uuid anchor;
  std::size_t first{}, end{};
  friend bool operator==(const PointAnchorSource&, const PointAnchorSource&) = default;
};

// Disposable source-contour identity survives trimming and live rounding so
// appearance attached to one authored curve cannot leak onto another curve.
struct PathContourSource final {
  Uuid contour;
  std::size_t first{}, end{};
  friend bool operator==(const PathContourSource&, const PathContourSource&) = default;
};

// Disposable parameterization of an exactly subdivided cubic. Derivative
// controls are B'(t) / 3 in the unsplit parameter domain and path-local space.
// Keeping them avoids recovering higher derivatives from tiny rounded handles.
struct CubicSourceSpan final {
  std::size_t element{};
  std::array<Point, 4> fragment{};
  std::array<Point, 3> derivative_controls{};
  double parameter_start{};
  double parameter_end{1.0};
  [[nodiscard]] bool matches(const CanonicalPath& path) const noexcept;
  friend bool operator==(const CubicSourceSpan&, const CubicSourceSpan&) = default;
};

// Content fingerprint of a published path, computed on first use. Copies and
// assignments start empty, so an edited copy never inherits a stale value, and
// equality ignores it. Only fingerprint a path that is no longer being edited.
class PathFingerprintMemo final {
public:
  PathFingerprintMemo() noexcept = default;
  PathFingerprintMemo(const PathFingerprintMemo&) noexcept {}
  PathFingerprintMemo& operator=(const PathFingerprintMemo&) noexcept {
    ready_.store(false, std::memory_order_relaxed);
    return *this;
  }
  template <class Compute>
  [[nodiscard]] ContentFingerprint get(Compute&& compute) const {
    if (ready_.load(std::memory_order_acquire))
      return {low_.load(std::memory_order_relaxed), high_.load(std::memory_order_relaxed)};
    const ContentFingerprint value = compute();
    // Concurrent first uses compute the same value; publishing it twice is harmless.
    low_.store(value.low, std::memory_order_relaxed);
    high_.store(value.high, std::memory_order_relaxed);
    ready_.store(true, std::memory_order_release);
    return value;
  }
  friend bool operator==(const PathFingerprintMemo&, const PathFingerprintMemo&) noexcept { return true; }

private:
  mutable std::atomic<std::uint64_t> low_{}, high_{};
  mutable std::atomic<bool> ready_{false};
};

struct CanonicalPath final {
  std::vector<PathElement> elements;
  Rect bounds{};
  FillRule fill_rule{FillRule::non_zero};
  std::vector<CubicSourceSpan> cubic_sources;
  std::vector<EvaluatedSelection> selections;
  std::vector<PointAnchorSource> point_anchors;
  std::vector<PathContourSource> contour_sources;
  PathFingerprintMemo fingerprint_memo{};
  friend bool operator==(const CanonicalPath&, const CanonicalPath&) = default;
};

// Fingerprint of everything CanonicalPath equality compares. Cache keys use it
// in place of the path's address.
[[nodiscard]] inline ContentFingerprint path_fingerprint(const CanonicalPath& path) {
  return path.fingerprint_memo.get([&] {
    ContentHasher hasher;
    const auto point = [&](Point value) { hasher << value.x << value.y; };
    hasher << path.elements.size();
    for (const auto& element : path.elements) {
      hasher << element.verb;
      for (const auto& value : element.points) point(value);
    }
    hasher << path.bounds.x << path.bounds.y << path.bounds.width << path.bounds.height << path.fill_rule;
    hasher << path.cubic_sources.size();
    for (const auto& span : path.cubic_sources) {
      hasher << span.element << span.parameter_start << span.parameter_end;
      for (const auto& value : span.fragment) point(value);
      for (const auto& value : span.derivative_controls) point(value);
    }
    hasher << path.selections.size();
    for (const auto& member : path.selections)
      hasher << member.selection.owner.text() << member.selection.key << member.first << member.end;
    hasher << path.point_anchors.size();
    for (const auto& anchor : path.point_anchors) hasher << anchor.anchor.text() << anchor.first << anchor.end;
    hasher << path.contour_sources.size();
    for (const auto& source : path.contour_sources) hasher << source.contour.text() << source.first << source.end;
    return hasher.finish();
  });
}

[[nodiscard]] inline Uuid path_contour_source(const CanonicalPath& path,
                                              std::size_t element) {
  for (const auto& source : path.contour_sources)
    if (element >= source.first && element < source.end) return source.contour;
  return {};
}

[[nodiscard]] inline bool path_has_only_points(const CanonicalPath& path) noexcept {
  return !path.elements.empty() && std::ranges::all_of(path.elements,
      [](const auto& element) { return element.verb == PathVerb::move; });
}

[[nodiscard]] inline bool selection_contains(const CanonicalPath& path,
    const SelectionSetRef& selection, std::size_t element) noexcept {
  return element < path.elements.size() && std::ranges::any_of(path.selections,
      [&](const auto& member) { return member.selection == selection &&
          element >= member.first && element < member.end; });
}

inline void select_path(CanonicalPath& path, const Uuid& owner, std::string key) {
  if (!path.elements.empty())
    path.selections.push_back({{owner, std::move(key)}, 0, path.elements.size()});
}

// Sets naming points rather than segments: point tags, the corner-like parts and a
// Point Loom's First and Last. A segment split into pieces keeps them only on the
// piece ending at its anchor.
[[nodiscard]] inline bool selection_marks_points(std::string_view key) noexcept {
  return key.starts_with("points/") || key == "generated/tips" || key == "generated/valleys" ||
         key == "generated/corners" || key == "generated/teeth" || key == "generated/roots" ||
         key == "generated/barbs" || key == "generated/tail" || key == "generated/first_and_last";
}

// `anchor` false: the output element is an inner piece of the input element, which
// keeps its segment sets but not its point sets.
inline void inherit_selection(const CanonicalPath& input, std::size_t element,
                               CanonicalPath& output, std::size_t first, bool anchor = true) {
  if (first >= output.elements.size()) return;
  for (const auto& source : input.contour_sources)
    if (element >= source.first && element < source.end) {
      // Borrow the identity while extending a span. Copying its UUID for every
      // deformed point allocates even though the output already owns the ID.
      const auto& contour = source.contour;
      if (!contour.empty()) {
        if (!output.contour_sources.empty() && output.contour_sources.back().contour == contour &&
            output.contour_sources.back().end == first)
          output.contour_sources.back().end = output.elements.size();
        else output.contour_sources.push_back({contour, first, output.elements.size()});
      }
      break;
    }
  for (const auto& member : input.selections)
    if (element >= member.first && element < member.end && first < output.elements.size() &&
        (anchor || !selection_marks_points(member.selection.key))) {
      const auto member_first = selection_marks_points(member.selection.key)
          ? output.elements.size() - 1 : first;
      const auto existing = std::ranges::find_if(output.selections, [&](const auto& value) {
        return value.selection == member.selection && value.end == member_first;
      });
      if (existing != output.selections.end()) existing->end = output.elements.size();
      else output.selections.push_back({member.selection, member_first, output.elements.size()});
    }
}

inline bool CubicSourceSpan::matches(const CanonicalPath& path) const noexcept {
  // A geometry-changing consumer may retain a copied path. Never use this
  // derivative cache after its corresponding control polygon has changed.
  if (element == 0 || element >= path.elements.size()) return false;
  const auto& current = path.elements[element];
  const auto& previous = path.elements[element - 1];
  if (current.verb != PathVerb::cubic || previous.verb == PathVerb::close) return false;
  const auto start = previous.points[previous.verb == PathVerb::cubic ? 2 :
                                     previous.verb == PathVerb::quadratic ? 1 : 0];
  return fragment[0] == start && fragment[1] == current.points[0] &&
      fragment[2] == current.points[1] && fragment[3] == current.points[2];
}

[[nodiscard]] inline const CubicSourceSpan* cubic_source_span(
    const CanonicalPath& path, std::size_t element) noexcept {
  for (const auto& source : path.cubic_sources)
    if (source.element == element && source.matches(path)) return &source;
  return nullptr;
}

}  // namespace vecto::core
