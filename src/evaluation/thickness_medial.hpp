#pragma once
// Exact local thickness: the medial axis of oriented polygon contours as
// one-parameter families of maximal inscribed disks. Thickness at p is twice the
// largest radius among recorded disks containing p (docs/features/thickness.md).
#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <vector>

namespace vecto::core::thickness {

// One boundary edge with the interior on its left; previous/next index the
// neighbouring edges of the same closed contour.
struct Edge final {
  Point a, b;
  std::uint32_t previous{}, next{};
};

enum class RecordKind : std::uint8_t { line, fan };

// A medial branch, parameterised so the radius never changes faster than the
// centre (the foot-point parameter along an edge is ill-conditioned).
//  line: centre origin + t*axis (unit axis), radius c[0] + c[1]*t, |c[1]| <= 1.
//  fan : disks through the vertex `origin`, centre origin + h*d(t) where d is the
//        tan-half-angle rotation of `axis`, h = c[0](1+t^2)/(c[1] + c[2]t + c[3]t^2).
struct Record final {
  RecordKind kind{};
  Point origin, axis;
  double c[4]{};
  double lo{}, hi{};
};

// A span of a record whose radius varies by at most 8/7 (fans also turn at most
// pi/8), with a capsule around every disk: chord c0..c2 grown by `reach`.
struct Piece final {
  std::uint32_t record{};
  double lo{}, hi{}, hmax{};
  Point c0, c2;
  double reach{};
};

struct Medial final {
  std::vector<Edge> edges;
  std::vector<Record> records;
  std::vector<Piece> pieces;  // Exactly descending hmax.
  double radius_limit{};
};

// Disks are capped at radius_limit, which yields exactly min(thickness, 2*limit).
[[nodiscard]] Medial build_medial(std::vector<Edge> edges, double radius_limit);

[[nodiscard]] double record_radius(const Record& record, double t) noexcept;
[[nodiscard]] Point record_center(const Record& record, double t) noexcept;
// Largest radius on [lo, hi] whose disk contains p, or -1 when none does.
[[nodiscard]] double evaluate_record(const Record& record, double lo, double hi, Point p) noexcept;

}  // namespace vecto::core::thickness
