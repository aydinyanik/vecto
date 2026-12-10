#include "path_following_wave.hpp"
#include "path_field_influence.hpp"
#include "wave_profile.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::length;
using geometry::point_math::cubic_point;
using geometry::point_math::cubic_derivative;
using geometry::point_math::cubic_second_derivative;
using geometry::point_math::lerp_exact;
using geometry::point_math::finite_point;
constexpr std::size_t maximum_periodic_intervals = 131072;
constexpr std::size_t maximum_output_segments = 262144;
constexpr unsigned maximum_depth = 20;

struct ContourProvenance final {
  std::size_t move{};
  std::optional<std::size_t> close;
  std::vector<std::size_t> elements;
};

// Only record element identities, never a second geometry/flattening model.
// Match build_arc_length_table's inclusion of zero-length authored segments and
// omission of an extra closing segment when the endpoint already equals start.
std::vector<ContourProvenance> source_elements(const CanonicalPath& input) {
  std::vector<ContourProvenance> result;
  Point current{}, start{};
  for (std::size_t i = 0; i < input.elements.size(); ++i) {
    const auto& element = input.elements[i];
    if (element.verb == PathVerb::move) {
      result.push_back({i, {}, {}});
      current = start = element.points[0];
    } else if (!result.empty()) {
      auto& contour = result.back();
      if (element.verb == PathVerb::close) {
        if (current != start) contour.elements.push_back(i);
        contour.close = i;
        current = start;
      } else {
        contour.elements.push_back(i);
        current = element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
      }
    }
  }
  return result;
}

// Frequency/Phase Fields vary along the contour. The wave angle integrates the
// sampled frequency (piecewise linear between nodes) so the local frequency is
// the Field's value instead of a chirp that grows with distance.
// Skew, Roundness and Fullness Fields are sampled at the same nodes and vary
// linearly between them. `breaks` holds the profile's corner and jump positions
// (cycle offsets), unwrapped so they change continuously from node to node.
struct PhaseNode final {
  double distance{}, angle{}, rate{}, phase{};
  double skew{}, roundness{}, fullness{};
  std::array<double, 2> breaks{};
};

struct WaveSample final {
  double distance{}, gain{};
  int side{1};
  WaveValue wave;
  geometry::PathCoordinate source;
  Point tangent{}, point{};
};

// +1 keeps the left normal; -1 flips it so positive Amplitude points outward
// on a closed contour (a positive shoelace area has its interior on the left).
double contour_orientation(const geometry::ArcLengthContour& contour) {
  if (!contour.closed || contour.segments.empty()) return 1.0;
  const Point first = contour.segments.front().cubic[0];
  Point previous = first;
  double area = 0.0;
  for (const auto& segment : contour.segments) {
    const auto& c = segment.cubic;
    for (int step = 1; step <= 8; ++step) {
      const Point point = cubic_point(c[0], c[1], c[2], c[3], step / 8.0);
      area += previous.x * point.y - point.x * previous.y;
      previous = point;
    }
  }
  area += previous.x * first.y - first.x * previous.y;
  return area > 0.0 ? -1.0 : 1.0;
}

class WaveMapper final {
public:
  WaveMapper(const CanonicalPath& input, const BendIntent& intent, double tolerance,
      CanonicalPath& output, std::size_t& count, const BendEvaluationContext& context)
      : input_(input), intent_(intent), tolerance_(tolerance), output_(output), count_(count),
        table_(geometry::build_arc_length_table(input, context.quality)), provenance_(source_elements(input)),
        field_(context, input, &intent), varying_(context.field_value || context.influence || context.component_influence),
        phase_fields_(static_cast<bool>(context.parameter_value)),
        phase_(std::remainder(intent.phase, 360.) * std::numbers::pi / 180.),
        profile_(intent.wave, false) {}

  bool run() {
    output_.fill_rule = input_.fill_rule;
    if (provenance_.size() != table_.contours.size()) return false;
    for (contour_ = 0; contour_ < table_.contours.size(); ++contour_) {
      const auto& contour = table_.contours[contour_];
      const auto& source = provenance_[contour_];
      if (source.elements.size() != contour.segments.size() || !std::isfinite(contour.length)) return false;
      field_.element(source.move);
      if (contour.length <= 1.0e-12) {
        if (!emit_move(input_.elements[source.move].points[0], source.move)) return false;
        if (contour.closed && !emit_close(*source.close)) return false;
        continue;
      }
      total_ = contour.length;
      orientation_ = contour_orientation(contour);
      whole_ = contour.closed && intent_.wave.whole_cycles;
      frequency_ = whole_ ? whole_wave_cycles(intent_.frequency, alternating()) : intent_.frequency;
      omega_ = 2 * std::numbers::pi * frequency_ / total_;
      if (phase_fields_) build_phase_nodes(source);
      std::vector<double> cuts;
      if (!periodic_cuts(cuts)) return false;
      bool moved = false;
      for (segment_ = 0; segment_ < contour.segments.size(); ++segment_) {
        const auto& segment = contour.segments[segment_];
        if (segment.length <= 0) continue;
        field_.element(source.elements[segment_]);
        auto a = sample(segment.cumulative, 1);
        if (!finite_point(a.point)) return false;
        if (!moved) {
          if (!emit_move(a.point, source.move)) return false;
          moved = true;
        } else if (coincident(last_, a.point)) {
          a.point = last_;
        } else {
          // Different one-sided source normals at a genuine corner can give
          // different offsets. Connect them without rounding away the corner.
          if (!emit_span({last_, lerp_exact(last_, a.point, 1./3), lerp_exact(last_, a.point, 2./3), a.point})) return false;
        }
        auto tangent = derivative(a);
        const double end = segment.cumulative + segment.length;
        const double roundoff = total_ * 32 * std::numeric_limits<double>::epsilon();
        for (auto cut = std::upper_bound(cuts.begin(), cuts.end(), a.distance + roundoff);; ++cut) {
          const double next = cut == cuts.end() || *cut >= end - roundoff ? end : *cut;
          // A cut on a profile corner or jump fits each side with its own
          // one-sided value and slope; other cuts share one sample.
          auto b = sample(next, -1);
          if (contour.closed && next == total_ && coincident(b.point, contour_start_))
            b.point = contour_start_;
          const auto end_tangent = derivative(b);
          if (!refit(a, b, tangent, end_tangent, 0)) return false;
          if (next == end) break;
          if (!profile_break(next)) {
            a = b;
            tangent = end_tangent;
            continue;
          }
          a = sample(next, 1);
          if (coincident(last_, a.point)) {
            a.point = last_;
          } else if (!emit_span({last_, lerp_exact(last_, a.point, 1./3), lerp_exact(last_, a.point, 2./3), a.point})) {
            return false;  // A Square or Sawtooth step.
          }
          tangent = derivative(a);
        }
      }
      if (contour.closed && moved && !emit_close(*source.close)) return false;
    }
    return true;
  }

private:
  bool alternating() const { return intent_.wave.bias == WaveBias::alternating; }
  // The profile at `distance`, with any Skew, Roundness and Fullness Fields applied.
  WaveProfile profile_at(double distance) const {
    if (!shape_fields_) return profile_;
    const auto [node, alpha, beta] = phase_interval(distance);
    const auto& next = *(node + 1);
    const double t = std::clamp((distance - node->distance) / (next.distance - node->distance), 0., 1.);
    auto shape = intent_.wave;
    shape.skew = std::lerp(node->skew, next.skew, t);
    shape.roundness = std::lerp(node->roundness, next.roundness, t);
    shape.fullness = std::lerp(node->fullness, next.fullness, t);
    return WaveProfile(shape, false);
  }
  // The wave value at `distance`; `side` < 0 takes the limit from shorter distances.
  WaveValue wave_at(double distance, int side) const {
    const double turn = 2 * std::numbers::pi;
    const double cycle = angle_at(distance) / turn;
    const auto profile = profile_at(distance);
    // Distance runs backwards through the cycle where the wave angle decreases.
    // A corner that a Skew Field moves faster than the wave advances also
    // reverses which side of it lies at shorter distances.
    double advance = rate_at(distance) / turn;
    if (shape_fields_) {
      const auto [node, alpha, beta] = phase_interval(distance);
      const auto& next = *(node + 1);
      const auto breaks = profile.breakpoints();
      for (std::size_t index = 0; index < breaks.size(); ++index) {
        if (std::abs(std::remainder(cycle - breaks[index], 1.)) >= 1e-9) continue;
        advance -= (next.breaks[index] - node->breaks[index]) / (next.distance - node->distance);
        break;
      }
    }
    return profile.at(cycle, advance < 0 ? -side : side);
  }
  // True where the profile's two one-sided limits differ (a corner or jump).
  bool profile_break(double distance) const {
    if (profile_.breakpoints().empty()) return false;
    const double cycle = angle_at(distance) / (2 * std::numbers::pi);
    const auto profile = profile_at(distance);
    const auto before = profile.at(cycle, -1);
    const auto after = profile.at(cycle, 1);
    return before.normal != after.normal || before.normal_slope != after.normal_slope ||
           before.tangent != after.tangent || before.tangent_slope != after.tangent_slope;
  }
  bool coincident(Point a, Point b) const {
    // Snap only floating-point noise, not a real discontinuity in the source
    // normal, field mask or waveform. In particular, avoid a microscopic close
    // edge on an otherwise smooth periodic contour.
    const double scale = std::max({1., total_, std::abs(a.x), std::abs(a.y), std::abs(b.x), std::abs(b.y)});
    return length(sub(a, b)) <= scale * 32 * std::numeric_limits<double>::epsilon();
  }
  void build_phase_nodes(const ContourProvenance& source) {
    const auto count = static_cast<std::size_t>(std::clamp(std::ceil(total_ / (16 * tolerance_)), 16., 1024.));
    nodes_.resize(count + 1);
    for (std::size_t i = 0; i <= count; ++i) {
      auto& node = nodes_[i];
      node.distance = total_ * static_cast<double>(i) / static_cast<double>(count);
      const auto at = geometry::path_coordinate_at(table_, contour_, node.distance / total_);
      field_.element(source.elements[std::min(at.segment, source.elements.size() - 1)]);
      node.rate = 2 * std::numbers::pi / total_ *
          field_.parameter(kDeformerFrequency, intent_.frequency, 0, at.point, at.parameter);
      node.phase = field_.parameter(kDeformerPhase, intent_.phase, 0, at.point, at.parameter) * std::numbers::pi / 180.;
      const auto& wave = intent_.wave;
      node.skew = std::clamp(field_.parameter(kWaveSkew, wave.skew, 0, at.point, at.parameter), -100., 100.);
      node.roundness = std::clamp(field_.parameter(kWaveRoundness, wave.roundness, 0, at.point, at.parameter), 0., 100.);
      node.fullness = std::clamp(field_.parameter(kWaveFullness, wave.fullness, 0, at.point, at.parameter), 0., 100.);
    }
    const auto& front = nodes_.front();
    shape_fields_ = std::ranges::any_of(nodes_, [&](const PhaseNode& node) {
      return node.skew != front.skew || node.roundness != front.roundness || node.fullness != front.fullness;
    });
    // A uniform result (no shape Field, or a constant one) keeps one exact profile.
    auto uniform = intent_.wave;
    if (!shape_fields_) {
      uniform.skew = front.skew;
      uniform.roundness = front.roundness;
      uniform.fullness = front.fullness;
    }
    profile_ = WaveProfile(uniform, false);
    const auto count_breaks = profile_.breakpoints().size();
    for (std::size_t i = 0; i <= count; ++i) {
      auto& node = nodes_[i];
      auto shape = intent_.wave;
      shape.skew = node.skew;
      shape.roundness = node.roundness;
      shape.fullness = node.fullness;
      const WaveProfile profile(shape, false);
      for (std::size_t index = 0; index < count_breaks; ++index) {
        const double at = profile.breakpoints()[index];
        node.breaks[index] = i == 0 ? at : nodes_[i - 1].breaks[index] +
            std::remainder(at - nodes_[i - 1].breaks[index], 1.);
      }
    }
    const auto integrate = [&] {
      for (std::size_t i = 0; i <= count; ++i) {
        auto& node = nodes_[i];
        node.angle = i == 0 ? node.phase : nodes_[i - 1].angle - nodes_[i - 1].phase + node.phase +
            (node.distance - nodes_[i - 1].distance) * (nodes_[i - 1].rate + node.rate) * .5;
      }
    };
    integrate();
    if (!whole_) return;
    // Whole Cycles scales the sampled Frequency so the contour holds a whole
    // number of cycles while keeping the Field's relative variation.
    const auto& last = nodes_.back();
    const double cycles = (last.angle - last.phase - (nodes_.front().angle - nodes_.front().phase)) /
        (2 * std::numbers::pi);
    if (!(cycles > 0)) return;
    const double scale = whole_wave_cycles(cycles, alternating()) / cycles;
    for (auto& node : nodes_) node.rate *= scale;
    integrate();
  }
  // Interval holding `distance`, with the angle as phi(s) = angle + alpha s + beta s^2.
  std::tuple<const PhaseNode*, double, double> phase_interval(double distance) const {
    const auto next = std::upper_bound(nodes_.begin() + 1, nodes_.end() - 1, distance,
        [](double d, const PhaseNode& node) { return d < node.distance; });
    const auto& a = *(next - 1);
    const auto& b = *next;
    const double h = b.distance - a.distance;
    return {&a, a.rate + (b.phase - a.phase) / h, (b.rate - a.rate) / (2 * h)};
  }
  double angle_at(double distance) const {
    if (!phase_fields_) return omega_ * distance + phase_;
    const auto [node, alpha, beta] = phase_interval(distance);
    const double s = distance - node->distance;
    return node->angle + s * (alpha + beta * s);
  }
  double rate_at(double distance) const {
    if (!phase_fields_) return omega_;
    const auto [node, alpha, beta] = phase_interval(distance);
    return alpha + 2 * beta * (distance - node->distance);
  }
  // Cuts at equal steps of accumulated |angle| change; a constant Field gives
  // the same uniform cuts as the authored wave.
  bool field_periodic_cuts(std::vector<double>& cuts, std::size_t per_cycle) const {
    double variation = 0;
    for (std::size_t i = 1; i < nodes_.size(); ++i) variation += std::abs(nodes_[i].angle - nodes_[i - 1].angle);
    // The summed variation carries roundoff; do not add an interval for it.
    const double intervals = std::ceil(std::max(1., variation / (2 * std::numbers::pi) * static_cast<double>(per_cycle) - 1e-9));
    if (!std::isfinite(intervals) || intervals > static_cast<double>(maximum_periodic_intervals)) return false;
    const auto count = static_cast<std::size_t>(intervals);
    cuts.reserve(count + 16);
    cuts.push_back(0);
    const double step = variation / static_cast<double>(count);
    double reached = 0;
    std::size_t next = 1;
    for (std::size_t i = 1; i < nodes_.size() && step > 0; ++i) {
      const double change = std::abs(nodes_[i].angle - nodes_[i - 1].angle);
      for (; next < count && static_cast<double>(next) * step < reached + change; ++next)
        cuts.push_back(std::lerp(nodes_[i - 1].distance, nodes_[i].distance,
                                 (static_cast<double>(next) * step - reached) / change));
      reached += change;
    }
    cuts.push_back(total_);
    // Profile corners and jumps: roots of phi(s) = 2 pi (break(s) + k) inside each
    // interval, where a Skew Field moves the break linearly between nodes.
    const double turn = 2 * std::numbers::pi;
    for (std::size_t index = 0; index < profile_.breakpoints().size(); ++index)
    for (std::size_t i = 0; i + 1 < nodes_.size(); ++i) {
      const auto& a = nodes_[i];
      const auto& b = nodes_[i + 1];
      const double h = b.distance - a.distance;
      const auto [node, alpha, beta] = phase_interval(a.distance + h * .5);
      // F(s) = base + linear s + beta s^2 is the angle measured from the break.
      const double base = a.angle - turn * a.breaks[index];
      const double linear = alpha - turn * (b.breaks[index] - a.breaks[index]) / h;
      const double end_value = b.angle - turn * b.breaks[index];
      double low = std::min(base, end_value), high = std::max(base, end_value);
      if (beta != 0) {
        const double vertex = -linear / (2 * beta);
        if (vertex > 0 && vertex < h) {
          const double extreme = base + vertex * (linear + beta * vertex);
          low = std::min(low, extreme); high = std::max(high, extreme);
        }
      }
      const auto first = static_cast<long>(std::ceil(low / turn));
      const auto last = static_cast<long>(std::floor(high / turn));
      for (long corner = first; corner <= last; ++corner) {
        const double c = base - turn * static_cast<double>(corner);
        const auto add_root = [&](double s) { if (s > 0 && s < h) cuts.push_back(a.distance + s); };
        if (std::abs(beta) * h < 1e-12 * std::max(1., std::abs(linear))) {
          if (linear != 0) add_root(-c / linear);
        } else if (const double disc = linear * linear - 4 * beta * c; disc >= 0) {
          // Numerically stable quadratic roots.
          const double q = -.5 * (linear + std::copysign(std::sqrt(disc), linear));
          if (q != 0) add_root(c / q);
          add_root(q / beta);
        }
      }
    }
    return true;
  }
  bool periodic_cuts(std::vector<double>& cuts) const {
    const double amplitude = std::abs(intent_.amplitude);
    const double angular_step = std::clamp(std::sqrt(8 * tolerance_ / std::max(amplitude, tolerance_)),
        std::numbers::pi / 128., std::numbers::pi / 8.);
    auto per_cycle = static_cast<std::size_t>(std::ceil(2 * std::numbers::pi / angular_step));
    per_cycle = std::max<std::size_t>(32, (per_cycle + 3) / 4 * 4);
    if (phase_fields_) {
      if (!field_periodic_cuts(cuts, per_cycle)) return false;
      merge_close_cuts(cuts);
      return true;
    }
    const double intervals = std::ceil(std::max(1., std::abs(frequency_) * static_cast<double>(per_cycle)));
    if (!std::isfinite(intervals) || intervals > static_cast<double>(maximum_periodic_intervals)) return false;
    const auto count = static_cast<std::size_t>(intervals);
    cuts.reserve(count + 16);
    for (std::size_t i = 0; i <= count; ++i) cuts.push_back(total_ * static_cast<double>(i) / static_cast<double>(count));
    if (frequency_ != 0) {
      const double turn = 2 * std::numbers::pi;
      const double end = phase_ + turn * frequency_;
      for (const double offset : profile_.breakpoints()) {
        const auto first = static_cast<long>(std::ceil(std::min(phase_, end) / turn - offset));
        const auto last = static_cast<long>(std::floor(std::max(phase_, end) / turn - offset));
        for (long corner = first; corner <= last; ++corner) {
          const double distance = (turn * (offset + static_cast<double>(corner)) - phase_) / omega_;
          if (distance > 0 && distance < total_) cuts.push_back(distance);
        }
      }
    }
    merge_close_cuts(cuts);
    return true;
  }
  // A breakpoint cut can land a roundoff away from a uniform cut. Both would
  // snap to the same profile corner, leaving a degenerate interval whose
  // one-sided samples disagree, so merge cuts closer than that snap window
  // (WaveProfile snaps within 1e-9 of a cycle).
  void merge_close_cuts(std::vector<double>& cuts) const {
    std::ranges::sort(cuts);
    double cycles = std::abs(frequency_);
    for (const auto& node : nodes_)
      if (phase_fields_) cycles = std::max(cycles, std::abs(node.rate) * total_ / (2 * std::numbers::pi));
    const double gap = 4e-9 * total_ / std::max(cycles, 1e-6);
    std::size_t kept = 0;
    for (const double cut : cuts) {
      if (kept != 0 && cut - cuts[kept - 1] <= gap) {
        if (cut == total_) cuts[kept - 1] = total_;  // Keep the contour end exact.
        continue;
      }
      cuts[kept++] = cut;
    }
    cuts.resize(kept);
  }

  geometry::PathCoordinate coordinate(double distance) const {
    const auto& segment = table_.contours[contour_].segments[segment_];
    // Explicit one-sided endpoint coordinates preserve corners and ensure that
    // zero-length neighbours cannot redirect field sampling to another element.
    if (distance <= segment.cumulative)
      return {contour_, segment_, 0, distance / total_, segment.cubic[0], false};
    if (distance >= segment.cumulative + segment.length)
      return {contour_, segment_, 1, distance / total_, segment.cubic[3], false};
    auto result = geometry::path_coordinate_at(table_, contour_, distance / total_);
    if (result.segment < segment_) return {contour_, segment_, 0, distance / total_, segment.cubic[0], false};
    if (result.segment > segment_) return {contour_, segment_, 1, distance / total_, segment.cubic[3], false};
    return result;
  }
  double gain_at(double distance) {
    const auto at = coordinate(distance);
    const auto [amplitude, amount] = field_.value_and_amount(at.point, at.parameter);
    return amplitude * amount;
  }
  // `side` < 0 takes the limit from shorter distances at a profile corner or jump.
  WaveSample sample(double distance, int side = 1) {
    WaveSample result;
    result.distance = distance;
    result.side = side;
    result.source = coordinate(distance);
    result.tangent = geometry::path_tangent_at(table_, result.source);
    result.wave = wave_at(distance, side);
    const auto [amplitude, amount] = field_.value_and_amount(result.source.point, result.source.parameter);
    result.gain = amplitude * amount;
    const Point normal{-result.tangent.y, result.tangent.x};
    const auto offset = mul(add(mul(normal, result.wave.normal), mul(result.tangent, result.wave.tangent)),
        amplitude * orientation_);
    result.point = lerp_exact(result.source.point, add(result.source.point, offset), amount);
    return result;
  }
  // Derivatives of the wave's normal and tangent values per unit distance, taken
  // on the sample's side. Shape Fields change the profile itself along the
  // contour, so that case differentiates the evaluated wave numerically.
  std::pair<double, double> wave_rates(const WaveSample& value) const {
    const double cycles_per_distance = rate_at(value.distance) / (2 * std::numbers::pi);
    if (!shape_fields_)
      return {value.wave.normal_slope * cycles_per_distance, value.wave.tangent_slope * cycles_per_distance};
    // A millionth of a cycle: well clear of the breakpoint snap, far below any feature.
    const double cycles = std::max(std::abs(cycles_per_distance), 1. / total_);
    const double step = std::max(1e-6 / cycles, total_ * 1e-12) * (value.side < 0 ? -1. : 1.);
    const auto ahead = wave_at(value.distance + step, value.side);
    return {(ahead.normal - value.wave.normal) / step, (ahead.tangent - value.wave.tangent) / step};
  }
  // One-sided at a corner when `value` was sampled one-sided.
  Point derivative(const WaveSample& value) {
    const auto& segment = table_.contours[contour_].segments[segment_];
    const auto& c = segment.cubic;
    const auto velocity = cubic_derivative(c[0], c[1], c[2], c[3], value.source.parameter);
    const auto acceleration = cubic_second_derivative(c[0], c[1], c[2], c[3], value.source.parameter);
    const double speed = length(velocity);
    const double step = std::min(segment.length * 1e-4, std::max(total_ * 1e-7, tolerance_ * .01));
    const double before = std::max(segment.cumulative, value.distance - step);
    const double after = std::min(segment.cumulative + segment.length, value.distance + step);
    const double span = after - before;
    const auto normal = Point{-value.tangent.y, value.tangent.x};
    Point tangent_derivative{};
    if (speed > 1e-12) {
      const double curvature = geometry::point_math::cross(velocity, acceleration) / (speed * speed * speed);
      tangent_derivative = mul(normal, curvature);
    } else if (span > 0) {
      const auto a = geometry::path_tangent_at(table_, coordinate(before));
      const auto b = geometry::path_tangent_at(table_, coordinate(after));
      tangent_derivative = mul(sub(b, a), 1 / span);
    }
    const Point normal_derivative{-tangent_derivative.y, tangent_derivative.x};
    const double gain = value.gain * orientation_;
    const double gain_derivative = varying_ && span > 0
        ? (gain_at(after) - gain_at(before)) / span * orientation_ : 0;
    const auto& wave = value.wave;
    const auto [normal_rate, tangent_rate] = wave_rates(value);
    const double across = gain * wave.normal;
    const double across_derivative = gain * normal_rate + gain_derivative * wave.normal;
    const double along = gain * wave.tangent;
    const double along_derivative = gain * tangent_rate + gain_derivative * wave.tangent;
    return add(add(mul(value.tangent, 1 + along_derivative), mul(tangent_derivative, along)),
               add(mul(normal, across_derivative), mul(normal_derivative, across)));
  }
  bool refit(const WaveSample& a, const WaveSample& b, Point da, Point db, unsigned depth) {
    if (!finite_point(a.point) || !finite_point(b.point) || !finite_point(da) || !finite_point(db)) return false;
    const double span = b.distance - a.distance;
    const std::array<Point, 4> curve{a.point, add(a.point, mul(da, span / 3)), sub(b.point, mul(db, span / 3)), b.point};
    if (!finite_point(curve[1]) || !finite_point(curve[2])) return false;
    double error{};
    WaveSample middle;
    for (int i = 1; i < 8; ++i) {
      const double t = static_cast<double>(i) / 8;
      const auto actual = sample(std::lerp(a.distance, b.distance, t));
      if (!finite_point(actual.point)) return false;
      if (i == 4) middle = actual;
      const auto fitted = cubic_point(curve[0], curve[1], curve[2], curve[3], t);
      const double deviation = length(sub(actual.point, fitted));
      if (!finite_point(fitted) || !std::isfinite(deviation)) return false;
      error = std::max(error, deviation);
    }
    if (error <= tolerance_) {
      const auto& segment = table_.contours[contour_].segments[segment_];
      return emit_span(curve, b.distance == segment.cumulative + segment.length);
    }
    if (depth >= maximum_depth || count_ >= maximum_output_segments || middle.distance == a.distance || middle.distance == b.distance) return false;
    // Both children share the same derivative; adaptive subdivision introduces
    // no new optical-normal discontinuity on a smooth source interval.
    const auto tangent = derivative(middle);
    return refit(a, middle, da, tangent, depth + 1) && refit(middle, b, tangent, db, depth + 1);
  }
  bool emit_move(Point point, std::size_t source) {
    if (!finite_point(point)) return false;
    const auto first = output_.elements.size();
    output_.elements.push_back({PathVerb::move, {point, {}, {}}});
    inherit_selection(input_, source, output_, first);
    geometry::point_math::include_point(output_.bounds, first_bound_, point);
    last_ = contour_start_ = point;
    return true;
  }
  bool emit_span(const std::array<Point, 4>& curve, bool anchor = false) {
    if (count_ >= maximum_output_segments) return false;
    for (const auto point : curve) if (!finite_point(point)) return false;
    const auto first = output_.elements.size();
    if (!straight(curve)) {
      output_.elements.push_back({PathVerb::cubic, {curve[1], curve[2], curve[3]}});
      geometry::point_math::include_cubic_extrema(output_.bounds, first_bound_, curve);
    } else {
      // Triangle edges on straight sources and Square/Sawtooth steps stay lines.
      output_.elements.push_back({PathVerb::line, {curve[3], {}, {}}});
      geometry::point_math::include_point(output_.bounds, first_bound_, curve[3]);
    }
    inherit_selection(input_, provenance_[contour_].elements[segment_], output_, first, anchor);
    last_ = curve[3]; ++count_;
    return true;
  }
  bool straight(const std::array<Point, 4>& curve) const {
    const Point chord = sub(curve[3], curve[0]);
    const double chord_length = length(chord);
    const double limit = tolerance_ * 1e-3;
    const auto off_chord = [&](Point point) {
      const Point offset = sub(point, curve[0]);
      if (chord_length <= 1e-12) return length(offset);
      const double along = (offset.x * chord.x + offset.y * chord.y) / chord_length;
      const double across = std::abs(offset.x * chord.y - offset.y * chord.x) / chord_length;
      return along < -limit || along > chord_length + limit ? limit * 2 : across;
    };
    return off_chord(curve[1]) <= limit && off_chord(curve[2]) <= limit;
  }
  bool emit_close(std::size_t source) {
    if (count_ >= maximum_output_segments) return false;
    const auto first = output_.elements.size();
    output_.elements.push_back({PathVerb::close, {}});
    inherit_selection(input_, source, output_, first);
    ++count_;
    return true;
  }

  const CanonicalPath& input_;
  const BendIntent& intent_;
  double tolerance_;
  CanonicalPath& output_;
  std::size_t& count_;
  geometry::ArcLengthTable table_;
  std::vector<ContourProvenance> provenance_;
  PathFieldInfluence field_;
  bool varying_{}, phase_fields_{}, shape_fields_{}, first_bound_{true};
  std::vector<PhaseNode> nodes_;
  std::size_t contour_{}, segment_{};
  double phase_{}, total_{}, omega_{}, frequency_{}, orientation_{1};
  bool whole_{};
  WaveProfile profile_;
  Point last_{}, contour_start_{};
};
}

bool evaluate_path_following_wave(const CanonicalPath& input, const BendIntent& intent,
    double tolerance, CanonicalPath& output, std::size_t& segment_count, const BendEvaluationContext& context) {
  if (!std::isfinite(intent.amplitude) || !std::isfinite(intent.frequency) || !std::isfinite(intent.phase) ||
      !std::isfinite(tolerance) || tolerance <= 0) return false;
  for (const auto& element : input.elements)
    for (const auto point : element.points) if (!finite_point(point)) return false;
  return WaveMapper(input, intent, tolerance, output, segment_count, context).run();
}
}
