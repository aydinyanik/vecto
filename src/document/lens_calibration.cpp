#include "vecto/core/lens_calibration.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>

namespace vecto::core {
namespace {
bool finite(Point p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y); }
double cross(Point o, Point a, Point b) noexcept { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }
double distance(Point a, Point b) noexcept { return std::hypot(a.x - b.x, a.y - b.y); }
// The smallest distance between two layout points (the neighbourhood unit).
double layout_unit(const CalibrationTarget& target) noexcept {
  return target.kind == CalibrationTargetKind::asymmetric_circle_grid ? target.spacing * std::sqrt(2.) : target.spacing;
}
// Layout neighbours of each point: within 1.5 layout units (4-8 points on a grid), or 2.5 where those
// are collinear (an asymmetric grid's corner circle).
std::vector<std::vector<std::uint32_t>> layout_neighbours(const CalibrationTarget& target, const std::vector<Point>& layout) {
  const double unit = layout_unit(target);
  std::vector<std::vector<std::uint32_t>> result(layout.size());
  const auto columns = target.columns;
  // The neighbours themselves must span the plane (an affine map is fitted to them).
  const auto spread = [&](const std::vector<std::uint32_t>& set) {
    for (std::size_t a = 0; a < set.size(); ++a)
      for (std::size_t b = a + 1; b < set.size(); ++b)
        for (std::size_t c = b + 1; c < set.size(); ++c)
          if (std::abs(cross(layout[set[a]], layout[set[b]], layout[set[c]])) >= .5 * unit * unit) return true;
    return false;
  };
  for (std::size_t i = 0; i < layout.size(); ++i) {
    const auto r = std::uint32_t(i / columns);
    for (const double factor : {1.5, 2.5}) {
      // Only the rows that can hold neighbours are searched.
      const auto rows = std::uint32_t(std::ceil(factor * unit / target.spacing));
      const std::uint32_t r0 = r >= rows ? r - rows : 0, r1 = std::min(target.rows - 1, r + rows);
      result[i].clear();
      for (std::uint32_t rr = r0; rr <= r1; ++rr)
        for (std::uint32_t c = 0; c < columns; ++c) {
          const std::size_t j = std::size_t(rr) * columns + c;
          if (j != i && distance(layout[i], layout[j]) <= factor * unit) result[i].push_back(std::uint32_t(j));
        }
      if (spread(result[i])) break;
    }
  }
  return result;
}
// Sum of the image triangles' orientation agreement with the layout (positive: a front view).
double orientation_votes(const std::vector<Point>& layout, std::span<const Point> points,
                         const std::vector<std::vector<std::uint32_t>>& neighbours, double unit, std::size_t* disagreements) {
  double votes = 0;
  std::size_t against = 0;
  for (std::size_t i = 0; i < layout.size(); ++i)
    for (std::size_t a = 0; a < neighbours[i].size(); ++a)
      for (std::size_t b = a + 1; b < neighbours[i].size(); ++b) {
        const auto ja = neighbours[i][a], jb = neighbours[i][b];
        const double l = cross(layout[i], layout[ja], layout[jb]);
        if (std::abs(l) < .5 * unit * unit) continue; // collinear in the layout
        const double s = cross(points[i], points[ja], points[jb]);
        if (s * l > 0) votes += 1; else { votes -= 1; ++against; }
      }
  if (disagreements) *disagreements = against;
  return votes;
}
} // namespace

bool valid_calibration_target(const CalibrationTarget& t) noexcept {
  return t.columns >= kCalibrationGridMin && t.columns <= kCalibrationGridMax && t.rows >= kCalibrationGridMin &&
         t.rows <= kCalibrationGridMax && std::isfinite(t.spacing) && t.spacing >= kCalibrationSpacingMin &&
         t.spacing <= kCalibrationSpacingMax && static_cast<std::size_t>(t.kind) < kCalibrationTargetLabels.size();
}
std::vector<Point> calibration_target_layout(const CalibrationTarget& t) {
  std::vector<Point> layout;
  if (!valid_calibration_target(t)) return layout;
  layout.reserve(std::size_t(t.columns) * t.rows);
  for (std::uint32_t r = 0; r < t.rows; ++r)
    for (std::uint32_t c = 0; c < t.columns; ++c) {
      const double x = t.kind == CalibrationTargetKind::asymmetric_circle_grid ? double(2 * c + r % 2) : double(c);
      layout.push_back({x * t.spacing, double(r) * t.spacing});
    }
  return layout;
}

bool calibration_points_consistent(const CalibrationTarget& target, std::span<const Point> points) noexcept {
  try {
    const auto layout = calibration_target_layout(target);
    if (layout.empty() || points.size() != layout.size()) return false;
    for (const auto& p : points) if (!finite(p)) return false;
    const double unit = layout_unit(target);
    const auto neighbours = layout_neighbours(target, layout);
    // Orientation: every local triangle as in a front view (no fold, no mirror).
    std::size_t against = 0;
    orientation_votes(layout, points, neighbours, unit, &against);
    if (against) return false;
    // Order: each point where an affine map of its neighbours' layout puts it (a swapped or shifted
    // point misses by about a spacing; perspective and lens curvature over one cell stay well below).
    for (std::size_t i = 0; i < layout.size(); ++i) {
      const auto& n = neighbours[i];
      if (n.size() < 3) return false;
      // Least squares p = A (l - l_i) + b over the neighbours (3x3 normal equations per axis).
      double s00{}, s01{}, s02{}, s11{}, s12{}, s22{};
      double tx0{}, tx1{}, tx2{}, ty0{}, ty1{}, ty2{};
      double spread{};
      for (const auto j : n) {
        const double u = (layout[j].x - layout[i].x) / unit, v = (layout[j].y - layout[i].y) / unit;
        s00 += u * u; s01 += u * v; s02 += u; s11 += v * v; s12 += v; s22 += 1;
        tx0 += u * points[j].x; tx1 += v * points[j].x; tx2 += points[j].x;
        ty0 += u * points[j].y; ty1 += v * points[j].y; ty2 += points[j].y;
        spread += distance(points[j], points[i]);
      }
      spread /= double(n.size());
      // Solve the symmetric 3x3 system for the constant term only (the prediction at u = v = 0).
      const double det = s00 * (s11 * s22 - s12 * s12) - s01 * (s01 * s22 - s12 * s02) + s02 * (s01 * s12 - s11 * s02);
      if (!(std::abs(det) > 1e-9)) return false;
      const auto constant = [&](double t0, double t1, double t2) {
        // Cramer's rule, third unknown.
        const double d = s00 * (s11 * t2 - t1 * s12) - s01 * (s01 * t2 - t1 * s02) + t0 * (s01 * s12 - s11 * s02);
        return d / det;
      };
      const Point predicted{constant(tx0, tx1, tx2), constant(ty0, ty1, ty2)};
      if (!(spread > 1e-6) || !(distance(predicted, points[i]) <= .25 * spread)) return false;
    }
    return true;
  } catch (...) { return false; }
}
bool calibration_front_order(const CalibrationTarget& target, std::vector<Point>& points) noexcept {
  try {
    const auto layout = calibration_target_layout(target);
    if (layout.empty() || points.size() != layout.size()) return false;
    const auto neighbours = layout_neighbours(target, layout);
    if (orientation_votes(layout, points, neighbours, layout_unit(target), nullptr) >= 0) return true;
    if (target.kind == CalibrationTargetKind::asymmetric_circle_grid) return false;
    // Mirrored read of a mirror-symmetric point set: reverse every row.
    for (std::uint32_t r = 0; r < target.rows; ++r)
      std::reverse(points.begin() + std::ptrdiff_t(r) * target.columns, points.begin() + std::ptrdiff_t(r + 1) * target.columns);
    return true;
  } catch (...) { return false; }
}

std::size_t CalibrationScan::bytes() const noexcept {
  std::size_t total = sizeof *this + detections.capacity() * sizeof(CalibrationDetection);
  for (const auto& d : detections) total += d.points.capacity() * sizeof(Point);
  return total;
}

CalibrationView calibration_view(const CalibrationTarget& target, std::span<const Point> points, double width, double height) noexcept {
  CalibrationView view;
  const std::size_t n = std::size_t(target.columns) * target.rows;
  if (points.size() != n || !(width > 0) || !(height > 0)) return view;
  double sx{}, sy{};
  for (const auto& p : points) { sx += p.x; sy += p.y; }
  view.x = sx / double(n) / width; view.y = sy / double(n) / height;
  // The outer corners in layout order: (0, 0), (C - 1, 0), (C - 1, R - 1), (0, R - 1).
  const auto& tl = points[0];
  const auto& tr = points[target.columns - 1];
  const auto& br = points[n - 1];
  const auto& bl = points[n - target.columns];
  const double area = .5 * std::abs(cross(tl, tr, br) + cross(tl, br, bl));
  view.scale = std::sqrt(std::max(0., area) / (width * height));
  const double left = distance(tl, bl), right = distance(tr, br), top = distance(tl, tr), bottom = distance(bl, br);
  view.tilt_x = left > 0 && right > 0 ? std::log(right / left) : 0;
  view.tilt_y = top > 0 && bottom > 0 ? std::log(bottom / top) : 0;
  return view;
}

std::array<std::uint32_t, 2> calibration_grid(double width, double height) noexcept {
  if (!(width > 0) || !(height > 0)) return {1, 1};
  const double cell = std::min(width, height) / 9;
  return {std::clamp(std::uint32_t(std::lround(width / cell)), 1u, 64u), std::clamp(std::uint32_t(std::lround(height / cell)), 1u, 64u)};
}

namespace {
std::vector<std::uint32_t> view_cells(std::span<const Point> points, double width, double height, std::array<std::uint32_t, 2> grid) {
  std::vector<std::uint32_t> cells;
  for (const auto& p : points) {
    const auto cx = std::uint32_t(std::clamp(std::floor(p.x / width * grid[0]), 0., double(grid[0] - 1)));
    const auto cy = std::uint32_t(std::clamp(std::floor(p.y / height * grid[1]), 0., double(grid[1] - 1)));
    cells.push_back(cy * grid[0] + cx);
  }
  std::ranges::sort(cells);
  cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
  return cells;
}
double view_distance(const CalibrationView& a, const CalibrationView& b) noexcept {
  // Position and scale in frame fractions; the tilt proxies weigh more (focal length and the
  // principal point need varied tilts).
  const double dx = a.x - b.x, dy = a.y - b.y, ds = a.scale - b.scale, tx = 1.5 * (a.tilt_x - b.tilt_x), ty = 1.5 * (a.tilt_y - b.tilt_y);
  return std::sqrt(dx * dx + dy * dy + ds * ds + tx * tx + ty * ty);
}
} // namespace

std::vector<CalibrationFrameRole> select_calibration_frames(const CalibrationScan& scan, std::span<const CalibrationFrameUse> uses) {
  const std::size_t n = scan.detections.size();
  std::vector<CalibrationFrameRole> roles(n, CalibrationFrameRole::unused);
  if (!n || !scan.width || !scan.height) return roles;
  const double width = scan.width, height = scan.height;
  const auto grid = calibration_grid(width, height);
  const auto use = [&](std::size_t i) { return i < uses.size() ? uses[i] : CalibrationFrameUse::automatic; };
  std::vector<CalibrationView> views(n);
  std::vector<std::vector<std::uint32_t>> cells(n);
  for (std::size_t i = 0; i < n; ++i) {
    views[i] = calibration_view(scan.target, scan.detections[i].points, width, height);
    cells[i] = view_cells(scan.detections[i].points, width, height, grid);
  }
  std::vector<char> covered(static_cast<std::size_t>(grid[0]) * grid[1], 0);
  std::vector<std::size_t> chosen; // calibration and held-out frames (the distance reference)
  std::size_t calibrating = 0, holding = 0;
  const auto take = [&](std::size_t i, CalibrationFrameRole role) {
    roles[i] = role;
    chosen.push_back(i);
    if (role == CalibrationFrameRole::calibrate) { ++calibrating; for (const auto c : cells[i]) covered[c] = 1; }
    else ++holding;
  };
  for (std::size_t i = 0; i < n; ++i)
    if (use(i) == CalibrationFrameUse::include && calibrating < kCalibrationMaxFrames) take(i, CalibrationFrameRole::calibrate);
  for (std::size_t i = 0; i < n; ++i) if (use(i) == CalibrationFrameUse::hold_out) take(i, CalibrationFrameRole::held_out);
  // The best automatic candidate: new coverage (share of its cells not yet covered) plus its distance to
  // the chosen views (capped), ties to the earlier frame. None when only near-duplicates remain.
  const auto best = [&](bool coverage) -> std::optional<std::size_t> {
    std::optional<std::size_t> pick;
    double score = -1;
    for (std::size_t i = 0; i < n; ++i) {
      if (use(i) != CalibrationFrameUse::automatic || roles[i] != CalibrationFrameRole::unused || cells[i].empty()) continue;
      double gain = 0;
      if (coverage) {
        std::size_t fresh = 0;
        for (const auto c : cells[i]) fresh += covered[c] ? 0 : 1;
        gain = double(fresh) / double(cells[i].size());
      }
      double nearest = 1;
      for (const auto j : chosen) nearest = std::min(nearest, view_distance(views[i], views[j]));
      if (chosen.empty()) nearest = views[i].scale; // the first pick: the largest view
      if (gain == 0 && nearest < .03) continue;
      const double s = gain + nearest;
      if (s > score) { score = s; pick = i; }
    }
    return pick;
  };
  // Held-out frames are reserved first (about 15 % of the frames there are, 2-6, when at least ten
  // frames show the target), so a short clip still keeps some aside.
  std::size_t eligible = 0;
  for (std::size_t i = 0; i < n; ++i) eligible += use(i) == CalibrationFrameUse::automatic && !cells[i].empty() ? 1 : 0;
  const std::size_t total = std::min(eligible + calibrating, kCalibrationAutoFrames);
  const std::size_t hold = total >= 10 ? std::clamp<std::size_t>(std::size_t(std::lround(.15 * double(total))), 2, 6) : 0;
  const std::size_t reserved = hold > holding ? hold - holding : 0;
  const std::size_t automatic_limit = eligible > reserved ? eligible - reserved : 0;
  const std::size_t wanted = std::min(std::max(kCalibrationAutoFrames, calibrating), kCalibrationMaxFrames);
  for (std::size_t picked = 0; calibrating < wanted && picked < automatic_limit; ++picked) {
    const auto pick = best(true);
    if (!pick) break;
    take(*pick, CalibrationFrameRole::calibrate);
  }
  while (holding < hold) {
    const auto pick = best(false);
    if (!pick) break;
    take(*pick, CalibrationFrameRole::held_out);
  }
  return roles;
}

double CalibrationCoverage::covered() const noexcept {
  if (cells.empty()) return 0;
  return double(std::ranges::count_if(cells, [](std::uint32_t c) { return c > 0; })) / double(cells.size());
}
CalibrationCoverage calibration_coverage(const CalibrationScan& scan, std::span<const CalibrationFrameRole> roles, CalibrationFrameRole which) {
  CalibrationCoverage coverage;
  const auto grid = calibration_grid(scan.width, scan.height);
  coverage.columns = grid[0]; coverage.rows = grid[1];
  coverage.cells.assign(std::size_t(grid[0]) * grid[1], 0);
  if (!scan.width || !scan.height) return coverage;
  const double width = scan.width, height = scan.height, cx = width / 2, cy = height / 2, corner = std::hypot(cx, cy);
  for (std::size_t i = 0; i < scan.detections.size() && i < roles.size(); ++i) {
    if (roles[i] != which) continue;
    ++coverage.frames;
    for (const auto& p : scan.detections[i].points) {
      const auto x = std::uint32_t(std::clamp(std::floor(p.x / width * grid[0]), 0., double(grid[0] - 1)));
      const auto y = std::uint32_t(std::clamp(std::floor(p.y / height * grid[1]), 0., double(grid[1] - 1)));
      ++coverage.cells[std::size_t(y) * grid[0] + x];
      ++coverage.points;
      const double rho = std::hypot(p.x - cx, p.y - cy) / corner;
      coverage.reach = std::max(coverage.reach, rho);
      const std::size_t quadrant = (p.x >= cx ? 1 : 0) + (p.y >= cy ? 2 : 0);
      coverage.quadrant_reach[quadrant] = std::max(coverage.quadrant_reach[quadrant], rho);
      if (rho > .6) ++coverage.outer_points;
    }
  }
  return coverage;
}
std::array<std::string, 6> calibration_coverage_support(const CalibrationCoverage& c) {
  std::array<std::string, 6> missing;
  const auto term = [&](CalibrationTerm t) -> std::string& { return missing[static_cast<std::size_t>(t)]; };
  if (c.frames < kCalibrationMinFrames) term(CalibrationTerm::focal) = "fewer than four frames show the whole target";
  const double weakest = *std::ranges::min_element(c.quadrant_reach);
  std::size_t near_corners = 0;
  for (const double q : c.quadrant_reach) near_corners += q >= .7 ? 1 : 0;
  if (c.reach < .35) term(CalibrationTerm::k1) = "the target never reached a third of the way to the frame corners";
  if (c.reach < .6 || c.outer_points < 20) term(CalibrationTerm::k2) = "the target never reached the outer part of the frame";
  if (weakest < .3) term(CalibrationTerm::principal_point) = "the target did not cover all four quadrants of the frame";
  if (weakest < .45 || c.reach < .6) term(CalibrationTerm::tangential) = "the target did not reach the outer part of every quadrant";
  if (c.reach < .8 || near_corners < 3) term(CalibrationTerm::k3) = "the target never reached the frame corners";
  return missing;
}

std::vector<double> calibration_residual_map(const CalibrationResult& result, std::uint32_t columns, std::uint32_t rows, double width,
                                             double height, bool held_out) {
  std::vector<double> sum(std::size_t(columns) * rows, 0), count(sum.size(), 0);
  if (!columns || !rows || !(width > 0) || !(height > 0)) return sum;
  for (const auto& r : result.residuals) {
    if (r.held_out != held_out || r.outlier) continue;
    const auto x = std::size_t(std::clamp(std::floor(r.position.x / width * columns), 0., double(columns - 1)));
    const auto y = std::size_t(std::clamp(std::floor(r.position.y / height * rows), 0., double(rows - 1)));
    sum[y * columns + x] += std::hypot(r.error.x, r.error.y);
    count[y * columns + x] += 1;
  }
  for (std::size_t i = 0; i < sum.size(); ++i) sum[i] = count[i] > 0 ? sum[i] / count[i] : -1;
  return sum;
}

std::string calibration_result_text(const CalibrationResult& r) {
  char line[256];
  std::string text(kCalibrationOutcomeLabels[static_cast<std::size_t>(r.outcome)]);
  if (r.outcome == CalibrationOutcome::failed) return text + (r.message.empty() ? std::string{} : ": " + r.message);
  std::snprintf(line, sizeof line, " · RMS %.3f px over %zu points", r.rms, r.observations);
  text += line;
  if (r.held_out_rms) {
    std::snprintf(line, sizeof line, " · held-out RMS %.3f px (%zu points)", *r.held_out_rms, r.held_out_observations);
    text += line;
  } else if (r.held_out_frames) {
    std::snprintf(line, sizeof line, " · none of the %zu held-out frames could be posed", r.held_out_frames);
    text += line;
  } else text += " · no held-out frames";
  const auto& lens = r.lens;
  std::snprintf(line, sizeof line, "\n%s · Focal %.1f px · Center %.1f, %.1f px", std::string(kLensModelLabels[static_cast<std::size_t>(lens.model)]).c_str(),
                lens.focal, lens.center.x, lens.center.y);
  text += line;
  std::snprintf(line, sizeof line, "\nK1 %.4f · K2 %.4f · K3 %.4f · P1 %.5f · P2 %.5f", lens.k1, lens.k2, lens.k3, lens.p1, lens.p2);
  text += line;
  const double focal_sigma = r.terms[static_cast<std::size_t>(CalibrationTerm::focal)].sigma_px;
  std::snprintf(line, sizeof line, "\nUncertainty (1 sigma): focal ±%.1f px · distortion ±%.2f px at the frame edge (released terms)",
                focal_sigma, r.distortion_sigma_px);
  text += line;
  if (r.center_sigma_px > 0) { std::snprintf(line, sizeof line, " · center ±%.1f px", r.center_sigma_px); text += line; }
  std::string locked;
  for (std::size_t i = 1; i < r.terms.size(); ++i) {
    if (r.terms[i].state == CalibrationTermState::released) continue;
    locked += (locked.empty() ? "" : "; ") + std::string(kCalibrationTermLabels[i]) + (r.terms[i].reason.empty() ? "" : " (" + r.terms[i].reason + ")");
  }
  if (!locked.empty()) text += "\nLocked: " + locked;
  // A term the coverage could not support is held at zero, not measured: the frame edge can be off by
  // more than the released terms' uncertainty says.
  std::string uncovered;
  for (const auto term : {CalibrationTerm::k2, CalibrationTerm::tangential, CalibrationTerm::k3})
    if (r.terms[static_cast<std::size_t>(term)].state == CalibrationTermState::locked_coverage)
      uncovered += (uncovered.empty() ? "" : ", ") + std::string(kCalibrationTermLabels[static_cast<std::size_t>(term)]);
  if (!uncovered.empty() && r.outcome == CalibrationOutcome::calibrated)
    text += "\n" + uncovered + " held at zero (not measured): the frame edge may be off by more than the uncertainty above; film the "
            "target into every corner to measure them";
  // Beyond what the target covered the lens is the model's extrapolation: say how far it reached.
  if (r.reach > 0 && r.reach < .9) {
    std::snprintf(line, sizeof line, "\nThe target reached %.0f %% of the way to the frame corners: beyond that the lens is extrapolated",
                  100 * r.reach);
    text += line;
  }
  if (!r.message.empty()) text += "\n" + r.message;
  return text;
}

std::optional<TrackingLens> tracking_lens_for_frame(const TrackingLens& lens, double from_width, double from_height, double to_width,
                                                    double to_height) noexcept {
  if (!(from_width > 0) || !(from_height > 0) || !(to_width > 0) || !(to_height > 0)) return std::nullopt;
  const double sx = to_width / from_width, sy = to_height / from_height;
  if (std::abs(sx / sy - 1) > .002) return std::nullopt;
  const double s = std::sqrt(sx * sy);
  auto result = lens;
  result.focal = lens.focal * s;
  result.center = {lens.center.x * sx, lens.center.y * sy};
  return result;
}
} // namespace vecto::core
