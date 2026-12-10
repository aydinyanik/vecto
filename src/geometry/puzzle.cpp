#include "vecto/geometry/puzzle.hpp"

#include "generate_path_outline.hpp"
#include "point_math.hpp"
#include "puzzle_internal.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace vecto::geometry {
namespace {

using namespace puzzle_detail;

// Pieces below this fraction of the average piece area merge into a neighbor.
constexpr double kSmallPieceFraction = 0.25;

struct Settings final {
  double tolerance{};
  double snap{};
  core::EvaluationQuality quality{core::EvaluationQuality::preview};
};

std::optional<core::Rect> control_bounds(const core::CanonicalPath& path) {
  core::Rect bounds{};
  bool first = true;
  for (const auto& element : path.elements) {
    const int count = point_math::control_point_count(element.verb);
    for (int index = 0; index < count; ++index) {
      const Point point = element.points[static_cast<std::size_t>(index)];
      if (std::isfinite(point.x) && std::isfinite(point.y)) {
        point_math::include_point(bounds, first, point);
      }
    }
  }
  if (first) {
    return std::nullopt;
  }
  return bounds;
}

std::size_t segment_count(std::span<const ArrangementInput> inputs) {
  std::size_t count = 0;
  for (const auto& input : inputs) {
    count += input.contour.points.size();
  }
  return count;
}

void append_closed_inputs(std::vector<ArrangementInput>& inputs, const Region& region,
                          OriginTag tag, EdgeKind kind) {
  for (std::size_t ring = 0; ring < region.rings.size(); ++ring) {
    ArrangementInput input;
    input.contour = {region.rings[ring], true};
    input.origin = make_origin(tag, ring);
    input.kind = kind;
    input.clip = CutClip::region;
    inputs.push_back(std::move(input));
  }
}

void append_segments(core::CanonicalPath& path, const EdgePath& edge) {
  for (const auto& segment : edge.segments) {
    if (segment.cubic) {
      path.elements.push_back(
          {core::PathVerb::cubic, {{segment.control1, segment.control2, segment.end}}});
    } else {
      path.elements.push_back({core::PathVerb::line, {{segment.end, {}, {}}}});
    }
  }
}

core::CanonicalPath piece_outline(const Arrangement& arrangement, const Chains& chains,
                                  const std::vector<EdgePath>& paths,
                                  const Arrangement::Face& face) {
  core::CanonicalPath path;
  path.fill_rule = core::FillRule::non_zero;
  for (const auto first : face.cycles) {
    const auto references = cycle_chains(arrangement, chains, first);
    const std::size_t move_at = path.elements.size();
    for (std::size_t at = 0; at < references.size(); ++at) {
      const auto& reference = references[at];
      const EdgePath edge = reference.forward ? paths[reference.chain]
                                              : reversed(paths[reference.chain]);
      if (at == 0) {
        path.elements.push_back({core::PathVerb::move, {{edge.start, {}, {}}}});
      }
      append_segments(path, edge);
    }
    // The close returns to the start; a final straight segment would repeat it.
    if (path.elements.size() > move_at + 2 &&
        path.elements.back().verb == core::PathVerb::line) {
      path.elements.pop_back();
    }
    path.elements.push_back({core::PathVerb::close, {}});
  }
  point_math::update_bounds(path);
  return path;
}

// Keys hash the cuts around each piece (grid lines, cell walls, cut curves, ring
// cuts), so they survive tab and gap edits and outline changes that keep the
// topology. Pieces with the same cuts are told apart by position.
std::vector<std::uint64_t> piece_keys(const Arrangement& arrangement,
                                      const core::PuzzleIntent& intent,
                                      const std::vector<bool>& border) {
  struct Entry final {
    std::uint64_t hash{};
    Point centroid{};
    std::size_t face{};
  };
  std::vector<Entry> entries;
  for (std::size_t face = 0; face < arrangement.faces.size(); ++face) {
    const auto& value = arrangement.faces[face];
    if (!value.piece) {
      continue;
    }
    std::vector<std::uint64_t> origins;
    for (const auto first : value.cycles) {
      std::uint32_t half = first;
      do {
        const auto& edge = arrangement.edges[half / 2];
        if (edge.kind == EdgeKind::cut) {
          origins.push_back(edge.origin);
        }
        half = arrangement.next[half];
      } while (half != first);
    }
    std::ranges::sort(origins);
    origins.erase(std::unique(origins.begin(), origins.end()), origins.end());
    std::uint64_t hash = combine_hash(static_cast<std::uint64_t>(intent.layout) + 1U,
                                      border[face] ? 2U : 1U);
    for (const auto origin : origins) {
      hash = combine_hash(hash, origin);
    }
    entries.push_back({hash, value.centroid, face});
  }
  std::ranges::sort(entries, [](const Entry& a, const Entry& b) {
    return std::tie(a.hash, a.centroid.y, a.centroid.x, a.face) <
        std::tie(b.hash, b.centroid.y, b.centroid.x, b.face);
  });
  std::vector<std::uint64_t> keys(arrangement.faces.size(), 0);
  std::uint64_t occurrence = 0;
  for (std::size_t at = 0; at < entries.size(); ++at) {
    occurrence = at > 0 && entries[at].hash == entries[at - 1].hash ? occurrence + 1 : 0;
    keys[entries[at].face] = combine_hash(entries[at].hash, occurrence);
  }
  return keys;
}

core::CanonicalPath cut_line_path(const Arrangement& arrangement, const Chains& chains,
                                  const std::vector<EdgePath>& paths) {
  core::CanonicalPath path;
  const auto is_piece = [&](std::int32_t face) {
    return face >= 0 && arrangement.faces[static_cast<std::size_t>(face)].piece;
  };
  for (std::size_t index = 0; index < chains.chains.size(); ++index) {
    const auto& chain = chains.chains[index];
    if (!is_piece(chain.left) && !is_piece(chain.right)) {
      continue;
    }
    const auto& edge = paths[index];
    path.elements.push_back({core::PathVerb::move, {{edge.start, {}, {}}}});
    append_segments(path, edge);
    if (chain.closed) {
      path.elements.push_back({core::PathVerb::close, {}});
    }
  }
  point_math::update_bounds(path);
  return path;
}

std::vector<ArrangementInput> layout_cuts(const LayoutFrame& frame,
                                          const core::PuzzleIntent& intent,
                                          const PuzzleLayoutInput& input) {
  switch (intent.layout) {
    case core::PuzzleLayout::grid:
      return grid_lines(frame, intent, input.context);
    case core::PuzzleLayout::flow:
      return flow_curves(frame, intent, grid_lines(frame, intent, input.context)).curves;
    case core::PuzzleLayout::irregular:
      return irregular_walls(frame, intent);
    case core::PuzzleLayout::cut_lines:
      return user_cut_lines(frame, input);
  }
  return {};
}

}  // namespace

PuzzleLayoutResult make_puzzle_layout(const PuzzleLayoutInput& input,
                                      const core::PuzzleIntent& intent) {
  PuzzleLayoutResult result;
  if (!core::valid_puzzle_intent(intent)) {
    return result;
  }
  const auto bounds = control_bounds(input.region);
  if (!bounds) {
    return result;
  }
  const double extent = std::hypot(bounds->width, bounds->height);
  if (!(extent > 0.0) || !std::isfinite(extent)) {
    return result;
  }
  Settings settings;
  settings.tolerance = std::clamp(extent * 1e-4, 1e-6, 0.1);
  settings.snap = extent * 1e-9;
  if (input.context) {
    settings.quality = input.context->quality;
  }

  // Overlapping contours are resolved first so every outline edge has a piece
  // on exactly one side.
  const auto normalized = core::normalize_canonical_fill(input.region);
  const core::CanonicalPath& source =
      normalized.path && !normalized.path->elements.empty() ? *normalized.path : input.region;
  const Region region = make_region(source, settings.tolerance);
  if (region.empty()) {
    return result;
  }

  const bool border = intent.inset_border && intent.border_width > 0.0;
  Region inner;
  if (border) {
    const auto inset = offset_filled_region(source, core::GenerateLineJoin::round,
                                            -intent.border_width, settings.quality);
    if (inset) {
      inner = make_region(*inset, settings.tolerance);
    }
  }

  LayoutFrame frame;
  frame.region = &region;
  frame.layout = border ? &inner : &region;
  frame.clip = border ? CutClip::inner : CutClip::region;
  frame.snap = settings.snap;
  frame.tolerance = settings.tolerance;

  std::vector<ArrangementInput> inputs;
  append_closed_inputs(inputs, region, OriginTag::outline, EdgeKind::outline);
  append_closed_inputs(inputs, inner, OriginTag::inner_contour, EdgeKind::cut);
  auto cuts = layout_cuts(frame, intent, input);
  inputs.insert(inputs.end(), std::make_move_iterator(cuts.begin()),
                std::make_move_iterator(cuts.end()));
  const bool ring_cut = border && !inner.empty();
  const bool independent = intent.border_cuts == core::PuzzleBorderCuts::independent;
  const auto add_ring_cuts = [&](std::span<const Point> starts) {
    auto ring = ring_cuts(region, starts, intent.border_width, settings.snap);
    inputs.insert(inputs.end(), std::make_move_iterator(ring.begin()),
                  std::make_move_iterator(ring.end()));
  };
  if (ring_cut && independent) {
    add_ring_cuts(equal_length_points(inner, intent.border_pieces));
  }
  std::size_t segments = segment_count(inputs);
  if (segments > input.segment_budget) {
    result.overflow = true;
    return result;
  }

  const Region* inner_region = border ? &inner : nullptr;
  Arrangement arrangement = build_arrangement(inputs, region, inner_region, settings.snap);
  if (ring_cut && !independent) {
    // Aligned: every cut that reaches the inner contour continues straight across
    // the ring to the nearest outline point. Hits closer together than the
    // spacing share one ring cut, so no ring piece becomes a sliver.
    const double spacing = std::max(intent.border_width, intent.minimum_edge);
    // Sharp corners of the inner contour get two cuts of their own, so the ring
    // does not wrap around them as one L-shaped piece; nearby continuations yield.
    const auto corners = ring_corners(inner, intent.border_width, settings.snap);
    std::vector<Point> hits;
    for (const Point hit : inner_contour_hits(arrangement)) {
      const bool near_corner = std::ranges::any_of(corners, [&](const RingCorner& corner) {
        return point_math::length(point_math::sub(hit, corner.point)) < spacing;
      });
      if (!near_corner) {
        hits.push_back(hit);
      }
    }
    add_ring_cuts(spaced_along(inner, hits, spacing));
    auto corner_cuts = corner_ring_cuts(region, corners, intent.border_width, settings.snap);
    inputs.insert(inputs.end(), std::make_move_iterator(corner_cuts.begin()),
                  std::make_move_iterator(corner_cuts.end()));
    segments = segment_count(inputs);
    if (segments > input.segment_budget) {
      result.overflow = true;
      return result;
    }
    arrangement = build_arrangement(inputs, region, inner_region, settings.snap);
  }
  if (arrangement.piece_count() > core::kPuzzleMaximumPieceCount) {
    result.overflow = true;
    return result;
  }
  // Generated layouts never leave slivers; Cut Lines keep the user's exact pieces.
  if (intent.layout != core::PuzzleLayout::cut_lines) {
    merge_small_pieces(arrangement, region, inner_region, settings.snap, kSmallPieceFraction);
  }
  std::vector<bool> border_face(arrangement.faces.size(), false);
  for (std::size_t face = 0; face < arrangement.faces.size(); ++face) {
    const auto& value = arrangement.faces[face];
    if (border && value.piece) {
      border_face[face] = inner.empty() ||
          !region_contains(inner, face_probe(arrangement, value, settings.snap));
    }
  }
  const auto keys = piece_keys(arrangement, intent, border_face);
  const Chains chains = build_chains(arrangement);

  TabContext tabs;
  tabs.arrangement = &arrangement;
  tabs.chains = &chains;
  tabs.intent = &intent;
  tabs.input = &input;
  tabs.face_keys = keys;
  tabs.tolerance = settings.tolerance;
  tabs.snap = settings.snap;
  const auto paths = build_edge_paths(tabs);

  // Outlines and Gap values first (Fields are read serially), then the Gap offsets, one
  // Boolean per piece, spread over the caller's workers.
  std::vector<PuzzlePiece> pieces;
  std::vector<double> gaps;
  for (std::size_t face = 0; face < arrangement.faces.size(); ++face) {
    const auto& value = arrangement.faces[face];
    if (!value.piece) {
      continue;
    }
    PuzzlePiece piece;
    piece.outline = piece_outline(arrangement, chains, paths, value);
    piece.center = value.centroid;
    piece.key = keys[face];
    piece.border = border_face[face];
    double gap = input.apply_gap ? intent.gap : 0.0;
    if (input.apply_gap && input.context) {
      gap = input.context->value(kPuzzleGap, intent.gap, piece.center,
                                 static_cast<std::uint32_t>(piece.key));
      gap = std::isfinite(gap) ? std::clamp(gap, 0.0, core::kPuzzleMaximumDistance) : intent.gap;
    }
    pieces.push_back(std::move(piece));
    gaps.push_back(gap);
  }
  std::vector<char> swallowed(pieces.size(), 0);
  const auto shrink = [&](std::size_t begin, std::size_t end) {
    for (std::size_t index = begin; index < end; ++index) {
      if (gaps[index] <= 0.0) {
        continue;
      }
      auto shrunk = offset_filled_region(pieces[index].outline, core::GenerateLineJoin::miter,
                                         -gaps[index] * 0.5, settings.quality);
      if (shrunk) {
        pieces[index].outline = std::move(*shrunk);
      } else {
        swallowed[index] = 1;  // the gap swallows the whole piece
      }
    }
  };
  if (std::ranges::any_of(gaps, [](double gap) { return gap > 0.0; })) {
    if (input.parallel) {
      input.parallel(pieces.size(), shrink);
    } else {
      shrink(0, pieces.size());
    }
  }
  for (std::size_t index = 0; index < pieces.size(); ++index) {
    if (swallowed[index]) {
      continue;
    }
    segments += pieces[index].outline.elements.size();
    result.pieces.push_back(std::move(pieces[index]));
  }
  result.cut_lines = cut_line_path(arrangement, chains, paths);
  segments += result.cut_lines.elements.size();
  if (segments > input.segment_budget) {
    return {{}, {}, true};
  }
  std::ranges::sort(result.pieces, [](const PuzzlePiece& a, const PuzzlePiece& b) {
    return std::tie(a.center.y, a.center.x, a.key) < std::tie(b.center.y, b.center.x, b.key);
  });
  return result;
}

}  // namespace vecto::geometry
