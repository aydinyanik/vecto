#include "vecto/core/speed_integral.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::core {
double speed_track_integral(const AnimationTrack& track, double from_frame, double to_frame,
    double base, double low, double high) noexcept {
  const double first = std::min(from_frame, to_frame), last = std::max(from_frame, to_frame);
  // Procedural motion has its own support: a tail runs past its interval's end key,
  // and oscillations inside an interval can fall between the Simpson probes. Cut at
  // the tail end and subdivide each procedural span so refinement sees it (CORE-026).
  constexpr int kProceduralPieces = 16;
  std::vector<double> boundaries;
  for (std::size_t i = 0; i < track.keys.size(); ++i) {
    const auto& key = track.keys[i];
    boundaries.push_back(key.frame);
    if (i + 1 >= track.keys.size() || (!key.procedure && !key.departure_procedure)) continue;
    const double end = std::max(track.keys[i + 1].frame, animation_tail_end(track, i));
    for (int piece = 1; piece <= kProceduralPieces; ++piece)
      boundaries.push_back(std::lerp(key.frame, end, double(piece) / kProceduralPieces));
  }
  std::vector<double> cuts{first, last};
  for (const double boundary : boundaries) if (boundary > first && boundary < last) cuts.push_back(boundary);
  // Repeated keys are real segment boundaries too. Without them, the Simpson
  // samples can all hit one cycle phase and miss every interior speed change.
  const auto repeated_cuts = [&](bool before) {
    if (track.keys.size() < 2) return true;
    const auto mode = before ? track.settings.before : track.settings.after;
    if (mode != AnimationExtrapolation::repeat && mode != AnimationExtrapolation::offset_repeat &&
        mode != AnimationExtrapolation::oscillate) return true;
    const double begin = track.keys.front().frame, end = track.keys.back().frame;
    if ((before && first >= begin) || (!before && last <= end)) return true;
    const double span = end - begin;
    if (!(span > 0) || !std::isfinite(span)) return false;
    const double near = before ? (begin - std::min(last, begin)) / span
                               : (std::max(first, end) - end) / span;
    const double far = before ? (begin - first) / span : (last - end) / span;
    const double first_cycle = std::floor(near) + 1;
    double last_cycle = std::ceil(far);
    const auto repetitions = before ? track.settings.before_repetitions : track.settings.after_repetitions;
    if (repetitions) last_cycle = std::min(last_cycle, double(repetitions));
    if (first_cycle > last_cycle) return true;
    if (!std::isfinite(first_cycle) || !std::isfinite(last_cycle) || last_cycle >= 0x1p53 ||
        last_cycle - first_cycle + 1 > double(65536 / boundaries.size())) return false;
    for (double cycle = first_cycle; cycle <= last_cycle; cycle += 1) {
      const double left = before ? begin - cycle * span : end + (cycle - 1) * span;
      const bool reverse = mode == AnimationExtrapolation::oscillate && std::fmod(cycle, 2.0) == 1;
      // A cycle repeats the keyed span only; a tail past the last key does not repeat.
      for (const double boundary : boundaries) {
        if (boundary > end) continue;
        const double cut = left + (reverse ? end - boundary : boundary - begin);
        if (!std::isfinite(cut)) return false;
        if (cut <= first || cut >= last) continue;
        if (cuts.size() >= 65536) return false;
        cuts.push_back(cut);
      }
    }
    return true;
  };
  if (!repeated_cuts(true) || !repeated_cuts(false))
    return std::numeric_limits<double>::quiet_NaN();
  std::ranges::sort(cuts);
  cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
  unsigned work{};
  const auto sample = [&](double frame) {
    ++work;
    const auto value = sample_track(track, frame);
    const auto* number = value ? std::get_if<double>(&*value) : nullptr;
    return std::clamp(number ? *number : base, low, high);
  };
  const auto integrate = [&](auto&& self, double a, double b, double fa, double fm, double fb,
      double whole, unsigned depth) -> double {
    const double m = (a+b)*.5, l = sample((a+m)*.5), r = sample((m+b)*.5);
    const double left = (m-a)*(fa+4*l+fm)/6, right = (b-m)*(fm+4*r+fb)/6;
    if (work > 65536) return std::numeric_limits<double>::quiet_NaN();
    if (!depth || std::abs(left+right-whole) < 1e-8 * std::max(1., b-a)) return left+right+(left+right-whole)/15;
    return self(self,a,m,fa,l,fm,left,depth-1)+self(self,m,b,fm,r,fb,right,depth-1);
  };
  double area{};
  for (std::size_t i=1; i<cuts.size(); ++i) {
    const double a=cuts[i-1], b=cuts[i], m=(a+b)*.5;
    if (a == b) continue;
    const double fa=sample(std::nextafter(a,b)), fm=sample(m), fb=sample(std::nextafter(b,a));
    area += integrate(integrate,a,b,fa,fm,fb,(b-a)*(fa+4*fm+fb)/6,14);
  }
  return to_frame < from_frame ? -area : area;
}
} // namespace vecto::core
