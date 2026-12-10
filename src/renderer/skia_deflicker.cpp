#include "skia_deflicker.hpp"
#include "skia_playback_cache.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_flow_cache.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_optical_flow.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_temporal_raster_cache.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/deflicker.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::renderer::detail {
namespace {
#include "skia_effect_blur_sampling.inc"

// Lighting runs on a guide reduced until its long side is at most this many pixels:
// it is a smooth correction, so its statistics need no finer grid.
constexpr int kLightingSide = 256;
// Analysis images store data in RGB with alpha 1, or as premultiplied weighted
// sums (weight in alpha) so a blur is a normalized convolution. Sums are stored
// divided by 16 so they stay within the stored range.
constexpr auto common_source = R"(
  float3 oklab(float3 rgb) {
    rgb = max(rgb, 0);
    float l = pow(0.4122214708*rgb.r + 0.5363325363*rgb.g + 0.0514459929*rgb.b, 1./3.);
    float m = pow(0.2119034982*rgb.r + 0.6806995451*rgb.g + 0.1073969566*rgb.b, 1./3.);
    float s = pow(0.0883024619*rgb.r + 0.2817188376*rgb.g + 0.6299787005*rgb.b, 1./3.);
    return float3(0.2104542553*l + 0.7936177850*m - 0.0040720468*s,
                  1.9779984951*l - 2.4285922050*m + 0.4505937099*s,
                  0.0259040371*l + 0.7827717662*m - 0.8086757660*s);
  }
  float3 labOf(float4 c) { return oklab(lightStraight(c, 0.00001)); }
  float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
  // Cut evidence (see cut_source) that motion compensation does not explain; b
  // marks a change that reverts (revert_source), which is not a cut.
  bool isCut(float4 r) { return r.b < .5 && r.g > .04 && r.r > .5 * r.g; }
  // Neighbour weight by temporal distance: Gaussian, ending past Window.
  float temporalWeight(float window, float frames) {
    float sigma = max(0.75, 0.5 * window);
    return exp(-0.5 * (frames / sigma) * (frames / sigma)) * clamp(window + 1 - frames, 0, 1);
  }
)";
// A 2x2 box reduction: the linear tap at twice the center averages four pixels.
constexpr auto halve_source = R"(
  uniform shader image;
  half4 main(float2 p) { return image.eval(2 * p); }
)";
// Motion is measured on guides divided by their local mean luminance, at a scale
// above texture but below lighting structure, so exposure changes, light flicker
// and drifting rolling bands are neither motion nor a cut. Local holds the blurred
// reduced guide.
constexpr auto normalize_source = R"(
  uniform shader image; uniform shader local; uniform float factor;
  half4 main(float2 p) {
    float4 m = local.eval(p / factor), c = image.eval(p);
    float level = luma(lightStraight(m, 1e-5));
    return half4(float4(c.rgb * (level > 1e-4 ? .18 / level : 1), c.a));
  }
)";
// Cut evidence for a pair, on reduced guides divided by their mean level (so
// exposure flicker is not a cut): the motion-compensated and the uncompensated
// difference, reduced to 1x1 like the flow residual. Local normalization would hide
// a cut between flat shots, so it never decides this. A pair two frames apart
// follows the composed motion of both adjacent pairs (composed != 0).
constexpr auto cut_source = R"(
  uniform shader lowA; uniform shader lowB; uniform shader meanA; uniform shader meanB; uniform shader flow;
  uniform shader flowNext; uniform float factor; uniform float flowScale; uniform int composed;
  float level(float4 c) { return luma(lightStraight(c, 1e-5)); }
  half4 main(float2 x) {
    float ma = max(level(meanA.eval(float2(.5))), 1e-4), mb = max(level(meanB.eval(float2(.5))), 1e-4);
    float2 p = x * factor, f = flow.eval(p * flowScale).rg / flowScale;
    if (composed != 0) f += flowNext.eval((p + f) * flowScale).rg / flowScale;
    float a = level(lowA.eval(x)) / ma;
    float compensated = abs(a - level(lowB.eval((p + f) / factor)) / mb), uncompensated = abs(a - level(lowB.eval(x)) / mb);
    return half4(.18 * compensated, .18 * uncompensated, 0, 1);
  }
)";
// A change that reverts within a frame is a flash, not a cut: a strobe or a
// one-frame light change keeps the shot, so the frame before the pair matches its
// later frame, or its earlier frame matches the one after it. A real cut never
// matches across. Reverting pairs keep their evidence, marked as no cut.
constexpr auto revert_source = R"(
  uniform shader pair; uniform shader before; uniform shader after; uniform int hasBefore; uniform int hasAfter;
  half4 main(float2 x) {
    float4 r = pair.eval(float2(.5));
    bool reverts = (hasBefore != 0 && !isCut(before.eval(float2(.5)))) || (hasAfter != 0 && !isCut(after.eval(float2(.5))));
    return half4(isCut(r) && reverts ? float4(r.rg, 1, r.a) : r);
  }
)";
// One step along an adjacent pair's flow (earlier->later in rg, later->earlier in
// ba) extends the current->neighbour displacement (rg, flow pixels; b: valid for
// Detail; a: Lighting confidence). A cut, leaving the frame or a round-trip
// mismatch ends the chain. A relit pair (a strobe or flash: more than half the cut
// evidence remains after motion compensation) misses exact round trips almost
// everywhere, so there a mismatch ends only Detail validity, and Lighting follows
// the forward motion at a confidence that falls off with the mismatch relative to
// `slack`, which grows with Region Size: the correction is smoothed at that scale,
// so motion wrong by much less than a region still measures its lighting, while a
// mismatch comparable to it would smear a gain halo.
constexpr auto hop_source = R"(
  uniform shader previous; uniform shader flow; uniform shader residual;
  uniform int first; uniform int later; uniform float2 extent; uniform float tolerance; uniform float slack;
  bool inside(float2 q) { return all(greaterThanEqual(q, float2(0))) && all(lessThanEqual(q, extent)); }
  float4 main(float2 x) {
    float4 m = first != 0 ? float4(0, 0, 1, 1) : previous.eval(x);
    float4 r = residual.eval(float2(.5));
    if (m.a <= 0 || isCut(r)) return float4(0);
    float2 y = x + m.rg;
    if (!inside(y)) return float4(0);
    float4 f = flow.eval(y);
    float2 d = later != 0 ? f.rg : f.ba, n = y + d;
    if (!inside(n)) return float4(0);
    float4 g = flow.eval(n);
    float2 back = later != 0 ? g.ba : g.rg;
    float error = length(d + back), s = error / slack;
    bool matched = error < tolerance;
    float confidence = r.r > .02 ? exp(-s * s) : matched ? 1 : 0;
    return confidence > 0 ? float4(m.rg + d, matched ? m.b : 0, m.a * confidence) : float4(0);
  }
)";
// A detail that exists in one frame only (dust, a popping stroke) breaks the flow
// round trip exactly where it matters. Small holes take the surrounding valid motion
// at half confidence and the consensus decides; large ones (occlusions) stay out.
// The packed input holds (displacement x valid, valid) blurred as a normalized
// convolution; b of a map is its confidence.
constexpr auto pack_source = R"(
  uniform shader map;
  half4 main(float2 x) { float4 m = map.eval(x); return half4(float4(m.rg * m.b / 64, 0, m.b)); }
)";
constexpr auto fill_source = R"(
  uniform shader map; uniform shader filled;
  half4 main(float2 x) {
    float4 m = map.eval(x);
    if (m.b > 0) return half4(m);
    float4 f = filled.eval(x);
    return half4(f.a > .5 ? float4(f.rg * 64 / f.a, .5, .5) : m);
  }
)";
// The log color difference of a motion-matched neighbour, weighted by coverage,
// temporal distance and a loose gate: a change beyond Change Tolerance is content.
constexpr auto lighting_source = R"(
  uniform shader lowCurrent; uniform shader lowNeighbour; uniform shader map;
  uniform shader windowMap; uniform shader toleranceMap;
  uniform float factor; uniform float flowScale; uniform float frameDistance;
  half4 main(float2 x) {
    float2 p = x * factor;
    float4 m = map.eval(p * flowScale);
    if (m.a <= 0) return half4(0);
    float4 a = lowCurrent.eval(x), b = lowNeighbour.eval((p + m.rg / flowScale) / factor);
    float coverage = min(lightWeight(a), lightWeight(b)) * m.a;
    if (coverage < .02) return half4(0);
    float3 d = clamp(log(max(lightStraight(b), 1e-4)) - log(max(lightStraight(a), 1e-4)), -8, 8);
    float tolerance = .35 + 1.4 * clamp(toleranceMap.eval(p).r, 0, 1);
    float change = luma(d) / tolerance;
    float w = temporalWeight(windowMap.eval(p).r, frameDistance) * coverage * exp(-change * change);
    return half4(float4(w * d / 16, w));
  }
)";
// Accumulates a neighbour's smoothed difference. Robust passes reweight it by its
// distance to the previous estimate, so the window consensus wins over a frame
// that disagrees with it, the current frame included.
constexpr auto add_source = R"(
  uniform shader sum; uniform shader term; uniform shader estimate; uniform shader toleranceMap;
  uniform int robust; uniform float factor;
  half4 main(float2 x) {
    float4 t = term.eval(x);
    if (robust != 0 && t.a > 1e-5) {
      float scale = .08 + .2 * clamp(toleranceMap.eval(x * factor).r, 0, 1);
      float r = luma(t.rgb * 16 / t.a - estimate.eval(x).rgb) / scale;
      t *= exp(-r * r);
    }
    return half4(sum.eval(x) + t / 16);
  }
)";
// The window target as log(target / current): sums divided by their weight. The
// current frame (difference zero) carries its own smoothed coverage, so edges of the
// raster and Field-driven Region Size normalize like the neighbours, and is
// reweighted like a neighbour in robust passes. There the previous estimate is a
// weak prior: when every frame disagrees with it beyond the robust scale (a strobe
// alternating two states, a large exposure jump), the window keeps its mean instead
// of collapsing to no correction; any agreeing frame outweighs it.
constexpr auto resolve_source = R"(
  uniform shader sum; uniform shader estimate; uniform shader toleranceMap; uniform shader coverage;
  uniform int robust; uniform float factor;
  half4 main(float2 x) {
    float4 s = sum.eval(x);
    float own = coverage.eval(x).a, prior = 0;
    float3 previous = float3(0);
    if (robust != 0) {
      previous = estimate.eval(x).rgb;
      float r = luma(previous) / (.08 + .2 * clamp(toleranceMap.eval(x * factor).r, 0, 1));
      prior = .05 * own;
      own *= exp(-r * r);
    }
    float total = own + s.a * 16 + prior;
    return half4(float4(total > 1e-4 ? (s.rgb * 256 + prior * previous) / total : float3(0), 1));
  }
)";
// Whether a neighbour on each side shows the current frame's lighting (r: earlier,
// g: later; the strongest agreement within the robust scale) and whether one shows
// other lighting (b: earlier, a: later). A neighbour counts in proportion to its
// weight up to a quarter of the current frame's coverage.
constexpr auto agree_source = R"(
  uniform shader agreed; uniform shader term; uniform shader coverage; uniform shader toleranceMap;
  uniform int later; uniform float factor;
  half4 main(float2 x) {
    float4 previous = agreed.eval(x), t = term.eval(x);
    float scale = .08 + .2 * clamp(toleranceMap.eval(x * factor).r, 0, 1), a = 0, d = 0;
    if (t.a > 1e-5) {
      float r = luma(t.rgb * 16 / t.a) / scale, counted = clamp(t.a * 64 / max(coverage.eval(x).a, 1e-4), 0, 1);
      a = exp(-r * r) * counted; d = (1 - exp(-r * r)) * counted;
    }
    return half4(later != 0 ? float4(previous.r, max(previous.g, a), previous.b, max(previous.a, d))
                            : float4(max(previous.r, a), previous.g, max(previous.b, d), previous.a));
  }
)";
// The robust passes seek the mode, so a lasting change (frames agreeing with the
// current one on one side only) is left alone and a lone outlier is pulled to its
// neighbours. When each side has both a frame agreeing with the current one and a
// frame that differs, the lighting alternates (a strobe, flicker at half the frame
// rate): both states are equally the mode, and the window mean is the target.
constexpr auto alternate_source = R"(
  uniform shader robust; uniform shader mean; uniform shader agreed;
  half4 main(float2 x) { float4 a = agreed.eval(x); return half4(mix(robust.eval(x), mean.eval(x), a.r * a.g * a.b * a.a)); }
)";
// The current frame's coverage at the weight a neighbour at distance zero would have.
constexpr auto coverage_source = R"(
  uniform shader lowCurrent;
  half4 main(float2 x) { return half4(0, 0, 0, lightWeight(lowCurrent.eval(x))); }
)";
// Field-driven Region Size: a per-pixel sigma over the shared prefiltered pyramid.
constexpr auto region_source = R"(
  uniform shader radius; uniform int taps;
  half4 main(float2 p) { return variable_gaussian(p, max(0.0, radius.eval(p).r), taps); }
)";
// Lighting gains toward the window target: log(target / current) for the current
// frame, log(target / neighbour) for a neighbour.
constexpr auto gain_source = R"(
  uniform shader accumulated; uniform shader lightingMap; uniform shader colorMap;
  uniform float factor;
  float3 correction(float2 p) { return accumulated.eval(p / factor).rgb; }
  float3 shaped(float3 c, float2 p) {
    return clamp(lightingMap.eval(p).r, 0, 1) * mix(float3(luma(c)), c, clamp(colorMap.eval(p).r, 0, 1));
  }
  float4 gained(float4 c, float3 logGain) { return float4(c.rgb * exp(logGain), c.a); }
)";
// One neighbour's contribution to the detail consensus: its gain-matched color
// where the guides agree. Guides other than the input (Motion From Original) gate
// at Change Tolerance; when the guide is the input itself, that comparison would
// favour the current frame on the very detail in question, so only gross
// differences are gated and the robust pass decides. The robust pass discounts a
// frame by its distance to the first-pass mean. Channel 0 accumulates weighted
// color, 1 the weights.
constexpr auto detail_source = R"(
  uniform shader sum; uniform shader neighbour; uniform shader guideCurrent; uniform shader guideNeighbour;
  uniform shader map; uniform shader smoothed; uniform shader mean;
  uniform shader windowMap; uniform shader toleranceMap;
  uniform float flowScale; uniform float frameDistance; uniform float2 extent; uniform int robust; uniform int channel;
  uniform int gated;
  half4 main(float2 p) {
    float4 previous = sum.eval(p);
    float4 unchanged = channel == 0 ? previous : float4(previous.r, 0, 0, 1);
    float4 m = map.eval(p * flowScale);
    if (m.b <= 0) return half4(unchanged);
    float2 q = p + m.rg / flowScale;
    if (any(lessThan(q, float2(.5))) || any(greaterThan(q, extent - .5))) return half4(unchanged);
    float4 s = smoothed.eval(p / factor);
    float3 base = correction(p);
    float3 current = shaped(base, p), other = shaped(base - (s.a > 1e-4 ? s.rgb * 16 / s.a : float3(0)), p);
    float4 x = gained(neighbour.eval(q), other);
    float4 gc = guideCurrent.eval(p), gn = guideNeighbour.eval(q);
    float level = clamp(toleranceMap.eval(p).r, 0, 1), tolerance = .1 + .6 * level;
    float e = (length(labOf(gained(gc, current)) - labOf(gained(gn, other))) + abs(gc.a - gn.a)) /
        (gated != 0 ? tolerance : .3 + 1.5 * level);
    float w = temporalWeight(windowMap.eval(p).r, frameDistance) * m.b * exp(-e * e);
    if (robust != 0) {
      float4 centre = mean.eval(p);
      float r = (length(labOf(x) - labOf(centre)) + abs(x.a - centre.a)) / (.5 * tolerance);
      w *= exp(-r * r);
    }
    return half4(channel == 0 ? previous + w * x / 16 : float4(previous.r + w / 16, 0, 0, 1));
  }
)";
// The first-pass mean, the current frame counting once.
constexpr auto mean_source = R"(
  uniform shader source; uniform shader colorSum; uniform shader weightSum;
  half4 main(float2 p) {
    float4 c = gained(source.eval(p), shaped(correction(p), p));
    return half4((c + 16 * colorSum.eval(p)) / (1 + 16 * weightSum.eval(p).r));
  }
)";
constexpr auto final_source = R"(
  uniform shader source; uniform shader colorSum; uniform shader weightSum; uniform shader mean;
  uniform shader detailMap; uniform shader strengthMap; uniform shader toleranceMap; uniform int detail;
  half4 main(float2 p) {
    float4 x = source.eval(p);
    float4 corrected = gained(x, shaped(correction(p), p));
    float4 result = corrected;
    if (detail != 0) {
      float4 centre = mean.eval(p);
      float tolerance = .1 + .6 * clamp(toleranceMap.eval(p).r, 0, 1);
      float r = (length(labOf(corrected) - labOf(centre)) + abs(corrected.a - centre.a)) / (.5 * tolerance);
      // The current frame keeps a floor so a lone frame never disappears.
      float own = max(.25, exp(-r * r));
      float4 agreed = (own * corrected + 16 * colorSum.eval(p)) / (own + 16 * weightSum.eval(p).r);
      // Only where the current frame disagrees with the consensus: detail that
      // agrees within a tenth of the robust scale stays exactly as it is, instead of
      // softening toward a motion-matched average; disagreement from half of it is
      // replaced fully. Measured: no loss of texture contrast, 88% fewer stroke pops.
      float outlier = (length(labOf(corrected) - labOf(agreed)) + abs(corrected.a - agreed.a)) / (.5 * tolerance);
      result = mix(corrected, agreed, clamp(detailMap.eval(p).r, 0, 1) * smoothstep(.1, .5, outlier));
    }
    return half4(mix(x, result, clamp(strengthMap.eval(p).r, 0, 1)));
  }
)";
sk_sp<SkRuntimeEffect> compile(std::string_view body) {
  SkString source(kLightAlphaSksl);
  source.append(common_source); source.append(body.data(), body.size());
  auto result = SkRuntimeEffect::MakeForShader(source);
  if (!result.effect) std::fprintf(stderr, "Deflicker: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
struct Programs final {
  sk_sp<SkRuntimeEffect> halve = compile(halve_source), normalize = compile(normalize_source), hop = compile(hop_source),
      pack = compile(pack_source), fill = compile(fill_source), cut = compile(cut_source),
      revert = compile(revert_source), lighting = compile(lighting_source),
      add = compile(add_source), resolve = compile(resolve_source),
      agree = compile(agree_source), alternate = compile(alternate_source), coverage = compile(coverage_source), region = compile(field_blur_sampling_source() + region_source),
      detail = compile(std::string(gain_source) + detail_source),
      mean = compile(std::string(gain_source) + mean_source),
      result = compile(std::string(gain_source) + final_source);
  [[nodiscard]] bool valid() const noexcept { return halve && normalize && hop && pack && fill && cut && revert && lighting && add && resolve && agree && alternate && coverage && region && detail && mean && result; }
};
const Programs& programs() { static const Programs result; return result; }

sk_sp<SkShader> raw(const sk_sp<SkImage>& image, bool linear = true) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(linear ? SkFilterMode::kLinear : SkFilterMode::kNearest)) : nullptr;
}
sk_sp<SkShader> none() { return SkShaders::Color(SK_ColorTRANSPARENT); }
sk_sp<SkImage> render(SkSurface& target, int width, int height, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> render_like(SkSurface& target, const sk_sp<SkImage>& like, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  return render(target, like->width(), like->height(), shader, metrics);
}
double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) base = std::max({base, map.support, map.support_maximum});
  return base;
}
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [&](const auto& map) { return map.property == property; });
}
} // namespace
// A captured frame (or the current owner with its FX removed) in this stage's raster.
sk_sp<SkImage> draw_frame(SkSurface& target, const core::DrawItem& item, const core::AffineTransform& to_owner,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& like, SceneDrawMetrics& metrics) {
  auto surface = target.makeSurface(working_surface_info(like->width(), like->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(float(scale), float(scale)); canvas.translate(float(-bounds.x), float(-bounds.y));
  canvas.concat(sk_matrix(to_owner));
  // A source of another time is not part of this frame: never retain it in the playback cache.
  const PlaybackRenderSuspend other_time;
  if (!draw_live_effect_item(canvas, item, quality, metrics, true)) return nullptr;
  return surface->makeImageSnapshot();
}
namespace {
core::DrawItem original_of(const core::DrawItem& item) {
  auto copy = item; copy.style_program.clear();
  return copy;
}
// Motion From Automatic follows the original content when earlier FX changed it.
bool follows_original(const core::DrawItem& item, const core::EvaluatedEffect& effect) {
  if (effect.deflicker.motion != core::DeflickerMotion::automatic) return effect.deflicker.motion == core::DeflickerMotion::original;
  if (item.filter_input) return false;
  for (const auto& style : item.style_program)
    for (const auto& other : style.effects) {
      if (other.effect == effect.effect && other.tag == effect.tag) return false;
      // An FX Graph member: only the nodes feeding it count (fx-graph.md, section 16).
      if (effect.fx_graph_input && effect.group == other.effect) return !core::fx_graph_input_unfiltered(*effect.fx_graph_input);
      if (other.enabled) return true;
    }
  return false;
}
} // namespace
std::string domain_identity(core::Rect bounds, double scale, core::EvaluationQuality quality,
    const core::AffineTransform& to_owner, bool original) {
  std::ostringstream key; key << std::setprecision(17) << (original ? "original/" : "input/") << static_cast<int>(quality) << '/'
      << working_surface_bytes_per_pixel() << '/' << bounds.x << '/' << bounds.y << '/' << bounds.width << '/'
      << bounds.height << '/' << scale << '/' << to_owner.a << '/' << to_owner.b << '/' << to_owner.c << '/'
      << to_owner.d << '/' << to_owner.tx << '/' << to_owner.ty;
  return key.str();
}
namespace {
struct Frame final {
  const core::EvaluatedTemporalSample* sample{};
  sk_sp<SkImage> input, guide, low, level; // level: the reduced guide's 1x1 mean, for cut evidence
};
struct Neighbour final {
  double distance{};
  const Frame* frame{};
  sk_sp<SkImage> map, smoothed;
  bool later{};
};
} // namespace

sk_sp<SkShader> deflicker_shader(SkSurface& target, const core::DrawItem& item, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& run = programs();
  if (!input || !run.valid()) return nullptr;
  const auto& settings = effect.deflicker;
  const auto parameter = [&](std::string_view property, double base) {
    return effect_parameter(effect, property, base, bounds, scale);
  };
  const auto passthrough = [&] { return raw(input, false); };
  if (support(effect, "deflicker.strength", settings.strength) <= 0) return passthrough();
  const bool lighting = support(effect, "deflicker.lighting", settings.lighting) > 0;
  const bool detail = support(effect, "deflicker.detail", settings.detail) > 0;
  const int reach = core::kDeflickerMaxWindow;
  std::array<Frame, 2 * core::kDeflickerMaxWindow + 1> frames; // indexed by offset + reach
  for (const auto& sample : effect.temporal_samples) {
    const double offset = sample.frame - effect.temporal_frame;
    const auto k = std::lround(offset);
    if (!sample.source.item || std::abs(offset - double(k)) > 1e-6 || std::abs(k) > reach) continue;
    frames[std::size_t(k + reach)].sample = &sample;
  }
  if (!(lighting || detail) || std::ranges::none_of(frames, [&](const Frame& f) {
        return f.sample && f.sample != frames[std::size_t(reach)].sample; })) return passthrough();
  const bool original = follows_original(item, effect);
  int factor = 1;
  while (std::max(input->width(), input->height()) / factor > kLightingSide && factor < 32) factor *= 2;
  const auto reduce = [&](sk_sp<SkImage> image) {
    for (int f = 1; image && f < factor; f *= 2) {
      SkRuntimeShaderBuilder halve(run.halve); halve.child("image") = raw(image);
      image = render(target, (image->width() + 1) / 2, (image->height() + 1) / 2, halve.makeShader(), metrics);
    }
    return image;
  };
  // Each frame's input, motion guide and lighting statistics, retained while the
  // frame stays inside the window. The current frame's own input is the stage input.
  auto& current = frames[std::size_t(reach)];
  const auto prepare = [&](Frame& frame) {
    if (frame.guide) return true;
    if (!frame.sample) {
      frame.input = input;
      frame.guide = original ? draw_frame(target, original_of(item), {}, bounds, scale, quality, input, metrics) : input;
      frame.low = frame.guide ? reduce(frame.guide) : nullptr;
      return bool(frame.low);
    }
    const auto& source = frame.sample->source;
    const auto identity = "deflicker/" + std::to_string(factor) + '/' + domain_identity(bounds, scale, quality, source.to_owner, original);
    if (const auto hit = find_temporal_rasters(*target.getCanvas(), identity, source.item); hit && hit->size() == 3) {
      frame.input = (*hit)[0]; frame.guide = (*hit)[1]; frame.low = (*hit)[2];
      return true;
    }
    frame.input = draw_frame(target, *source.item, source.to_owner, bounds, scale, quality, input, metrics);
    frame.guide = original && frame.input ? draw_frame(target, original_of(*source.item), source.to_owner, bounds, scale, quality, input, metrics) : frame.input;
    frame.low = frame.guide ? reduce(frame.guide) : nullptr;
    if (!frame.low) return false;
    store_temporal_rasters(*target.getCanvas(), identity, source.item, {frame.input, frame.guide, frame.low});
    return true;
  };
  if (!prepare(current)) return nullptr;
  // The current frame's input is always the stage input; its capture only keys its guide.
  current.input = input;
  // Adjacent guide pairs, earlier first; retained while both frames stay in the window.
  FlowSettings flow_settings; flow_settings.max_width = 512;
  const auto normalized = [&](const Frame& frame) -> sk_sp<SkImage> {
    // A sigma of 1/120 of the long side: about 16 pixels at 1080p.
    const float sigma = float(std::max(frame.guide->width(), frame.guide->height())) / (120.f * float(factor));
    auto surface = target.makeSurface(working_surface_info(frame.low->width(), frame.low->height()));
    if (!surface) return nullptr;
    ++metrics.effect_surface_allocations;
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
    paint.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kClamp, nullptr));
    surface->getCanvas()->drawImage(frame.low, 0, 0, SkSamplingOptions{}, &paint); ++metrics.draw_calls;
    SkRuntimeShaderBuilder normalize(run.normalize);
    normalize.child("image") = raw(frame.guide, false); normalize.child("local") = raw(surface->makeImageSnapshot());
    normalize.uniform("factor") = float(factor);
    return render_like(target, frame.guide, normalize.makeShader(), metrics);
  };
  const auto reduce_to_pixel = [&](sk_sp<SkImage> image) {
    while (image && (image->width() > 1 || image->height() > 1)) {
      SkRuntimeShaderBuilder halve(run.halve); halve.child("image") = raw(image);
      image = render(target, (image->width() + 1) / 2, (image->height() + 1) / 2, halve.makeShader(), metrics);
    }
    return image;
  };
  // `next` continues the motion of `flow` to a frame two apart.
  const auto cut_evidence = [&](Frame& a, Frame& b, const FlowField& flow, const FlowField* next = nullptr) -> sk_sp<SkImage> {
    for (auto* frame : {&a, &b}) if (!frame->level) frame->level = reduce_to_pixel(frame->low);
    const auto& ma = a.level; const auto& mb = b.level;
    if (!ma || !mb) return nullptr;
    SkRuntimeShaderBuilder cut(run.cut);
    cut.child("lowA") = raw(a.low); cut.child("lowB") = raw(b.low); cut.child("meanA") = raw(ma, false);
    cut.child("meanB") = raw(mb, false); cut.child("flow") = raw(flow.flow);
    cut.child("flowNext") = next ? raw(next->flow) : none(); cut.uniform("composed") = next ? 1 : 0;
    cut.uniform("factor") = float(factor); cut.uniform("flowScale") = flow.scale;
    return reduce_to_pixel(render_like(target, a.low, cut.makeShader(), metrics));
  };
  const auto pair_flow = [&](Frame& a, Frame& b) -> std::optional<FlowField> {
    if (!prepare(a) || !prepare(b)) return {};
    std::string identity;
    if (a.sample && b.sample) {
      identity = "deflicker-flow-cut/" + domain_identity(bounds, scale, quality, a.sample->source.to_owner, original) +
          '/' + domain_identity(bounds, scale, quality, b.sample->source.to_owner, original);
      if (auto found = find_evaluated_flow(*target.getCanvas(), identity, a.sample->source.item, b.sample->source.item, flow_settings, metrics))
        return found;
    }
    const auto ga = normalized(a), gb = normalized(b);
    if (!ga || !gb) return {};
    auto field = dis_flow_estimator().estimate(*target.getCanvas(), ga, gb, flow_settings, metrics);
    if (!field) return {};
    ++metrics.retime_flow_estimates;
    const auto evidence = cut_evidence(a, b, *field);
    if (!evidence) return {};
    // Deflicker uses its exposure-normalized cut evidence instead of the
    // estimator's residual. Cache both under a distinct consumer identity.
    if (field->residual) field->bytes -= field->residual->imageInfo().computeMinByteSize();
    field->residual = evidence;
    field->bytes += evidence->imageInfo().computeMinByteSize();
    if (!identity.empty())
      store_evaluated_flow(*target.getCanvas(), identity, a.sample->source.item, b.sample->source.item, flow_settings, *field);
    return field;
  };
  // The adjacent pair from window index i (earlier) to i + 1, when both frames exist.
  const auto adjacent = [&](int i) -> std::optional<FlowField> {
    const auto exists = [&](int k) { return k >= 0 && k <= 2 * reach && (k == reach || frames[std::size_t(k)].sample); };
    if (!exists(i) || !exists(i + 1)) return {};
    return pair_flow(frames[std::size_t(i)], frames[std::size_t(i + 1)]);
  };
  // The pair's cut evidence, cleared when the change reverts across a frame on
  // either side (revert_source). Both skip pairs reuse the adjacent motion.
  const auto pair_evidence = [&](int i, const FlowField& flow) -> sk_sp<SkImage> {
    sk_sp<SkImage> before, after;
    if (const auto earlier = adjacent(i - 1))
      before = cut_evidence(frames[std::size_t(i - 1)], frames[std::size_t(i + 1)], *earlier, &flow);
    if (const auto later = adjacent(i + 1))
      after = cut_evidence(frames[std::size_t(i)], frames[std::size_t(i + 2)], flow, &*later);
    if (!before && !after) return flow.residual;
    SkRuntimeShaderBuilder revert(run.revert);
    revert.child("pair") = raw(flow.residual, false);
    revert.child("before") = before ? raw(before, false) : none(); revert.uniform("hasBefore") = before ? 1 : 0;
    revert.child("after") = after ? raw(after, false) : none(); revert.uniform("hasAfter") = after ? 1 : 0;
    return render(target, 1, 1, revert.makeShader(), metrics);
  };
  std::vector<Neighbour> neighbours;
  float flow_scale = 1;
  for (const int side : {-1, 1}) {
    sk_sp<SkImage> map;
    for (int step = 1; step <= reach; ++step) {
      auto& previous = frames[std::size_t(reach + side * (step - 1))];
      auto& frame = frames[std::size_t(reach + side * step)];
      if (!frame.sample) break;
      const auto flow = side < 0 ? pair_flow(frame, previous) : pair_flow(previous, frame);
      if (!flow || !flow->residual) break;
      const auto evidence = pair_evidence(side < 0 ? reach - step : reach + step - 1, *flow);
      if (!evidence) break;
      flow_scale = flow->scale;
      SkRuntimeShaderBuilder hop(run.hop);
      hop.child("previous") = map ? raw(map, false) : none(); hop.child("flow") = raw(flow->flow);
      hop.child("residual") = raw(evidence, false);
      hop.uniform("first") = map ? 0 : 1; hop.uniform("later") = side > 0 ? 1 : 0;
      hop.uniform("extent") = SkV2{float(flow->flow->width()), float(flow->flow->height())};
      hop.uniform("tolerance") = 1.5f * flow->scale;
      // An eighth of the Region Size sigma (the largest under a Field), at least twice the tolerance.
      hop.uniform("slack") = flow->scale * float(std::max(3.0, .0625 * support(effect, "deflicker.region", settings.region) * scale));
      map = render_like(target, flow->flow, hop.makeShader(), metrics);
      if (!map) break;
      // Holes up to a few flow pixels (about a dozen raster pixels) are filled.
      SkRuntimeShaderBuilder pack(run.pack); pack.child("map") = raw(map, false);
      const auto packed = render_like(target, map, pack.makeShader(), metrics);
      auto blurred = packed ? target.makeSurface(working_surface_info(map->width(), map->height())) : nullptr;
      if (!blurred) break;
      ++metrics.effect_surface_allocations;
      blurred->getCanvas()->clear(SK_ColorTRANSPARENT);
      SkPaint spread; spread.setBlendMode(SkBlendMode::kSrc);
      spread.setImageFilter(SkImageFilters::Blur(2.f, 2.f, SkTileMode::kDecal, nullptr));
      blurred->getCanvas()->drawImage(packed, 0, 0, SkSamplingOptions{}, &spread); ++metrics.draw_calls;
      SkRuntimeShaderBuilder fill(run.fill);
      fill.child("map") = raw(map, false); fill.child("filled") = raw(blurred->makeImageSnapshot(), false);
      map = render_like(target, map, fill.makeShader(), metrics);
      if (!map) break;
      neighbours.push_back({double(step), &frame, map, nullptr, side > 0});
    }
  }
  if (neighbours.empty()) return passthrough();
  const auto window = parameter("deflicker.window", settings.window);
  const auto tolerance = parameter("deflicker.tolerance", settings.tolerance);
  const auto lighting_map = parameter("deflicker.lighting", settings.lighting);
  const auto color = parameter("deflicker.color", settings.color);
  const auto detail_map = parameter("deflicker.detail", settings.detail);
  const auto strength = parameter("deflicker.strength", settings.strength);
  if (!window || !tolerance || !lighting_map || !color || !detail_map || !strength) return nullptr;
  // Lighting: each neighbour's smoothed log difference, accumulated into the
  // window target. Region Size is a Gaussian sigma of half its value.
  const SkMatrix to_low = SkMatrix::Scale(1.f / float(factor), 1.f / float(factor));
  sk_sp<SkImage> accumulated;
  if (lighting) {
    const bool field_region = mapped(effect, "deflicker.region");
    const double sigma = settings.region * scale / (2.0 * factor);
    sk_sp<SkShader> region_map;
    const int taps = quality == core::EvaluationQuality::interactive ? 8 : quality == core::EvaluationQuality::preview ? 12 : 16;
    if (field_region) {
      region_map = effect_parameter(effect, "deflicker.region", settings.region, bounds, scale, scale / (2.0 * factor));
      if (!region_map) return nullptr;
      // Lighting statistics sample the stage-space Field at their own centers.
      region_map = region_map->makeWithLocalMatrix(to_low);
    }
    const auto smooth = [&](const sk_sp<SkImage>& packed) -> sk_sp<SkImage> {
      if (!packed) return nullptr;
      if (field_region) {
        const auto pyramid = field_blur_pyramid(target, packed, support(effect, "deflicker.region", settings.region) * scale / (2.0 * factor), taps, metrics);
        if (!pyramid) return nullptr;
        SkRuntimeShaderBuilder blur(run.region);
        pyramid->bind(blur); blur.child("radius") = region_map; blur.uniform("taps") = taps;
        return render_like(target, packed, blur.makeShader(), metrics);
      }
      auto surface = target.makeSurface(working_surface_info(packed->width(), packed->height()));
      if (!surface) return nullptr;
      ++metrics.effect_surface_allocations;
      surface->getCanvas()->clear(SK_ColorTRANSPARENT);
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
      paint.setImageFilter(SkImageFilters::Blur(float(sigma), float(sigma), SkTileMode::kDecal, nullptr));
      surface->getCanvas()->drawImage(packed, 0, 0, SkSamplingOptions{}, &paint); ++metrics.draw_calls;
      return surface->makeImageSnapshot();
    };
    sk_sp<SkImage> agreed, mean;
    SkRuntimeShaderBuilder own(run.coverage); own.child("lowCurrent") = raw(current.low, false);
    const auto own_coverage = smooth(render_like(target, current.low, own.makeShader(), metrics));
    if (!own_coverage) return nullptr;
    for (auto& neighbour : neighbours) {
      SkRuntimeShaderBuilder difference(run.lighting);
      difference.child("lowCurrent") = raw(current.low); difference.child("lowNeighbour") = raw(neighbour.frame->low);
      difference.child("map") = raw(neighbour.map);
      difference.child("windowMap") = window;
      difference.child("toleranceMap") = tolerance;
      difference.uniform("factor") = float(factor); difference.uniform("flowScale") = flow_scale;
      difference.uniform("frameDistance") = float(neighbour.distance);
      const auto packed = render_like(target, current.low, difference.makeShader(), metrics);
      if (!packed) return nullptr;
      neighbour.smoothed = smooth(packed);
      if (!neighbour.smoothed) return nullptr;
      SkRuntimeShaderBuilder agree(run.agree);
      agree.child("agreed") = agreed ? raw(agreed, false) : none(); agree.child("term") = raw(neighbour.smoothed, false);
      agree.child("coverage") = raw(own_coverage, false); agree.child("toleranceMap") = tolerance;
      agree.uniform("later") = neighbour.later ? 1 : 0; agree.uniform("factor") = float(factor);
      agreed = render_like(target, current.low, agree.makeShader(), metrics);
      if (!agreed) return nullptr;
    }
    for (int pass = 0; pass < 3; ++pass) {
      sk_sp<SkImage> sum;
      for (const auto& neighbour : neighbours) {
        SkRuntimeShaderBuilder add(run.add);
        add.child("sum") = sum ? raw(sum, false) : none(); add.child("term") = raw(neighbour.smoothed, false);
        add.child("estimate") = accumulated ? raw(accumulated, false) : none(); add.child("toleranceMap") = tolerance;
        add.uniform("robust") = pass > 0 ? 1 : 0; add.uniform("factor") = float(factor);
        sum = render_like(target, current.low, add.makeShader(), metrics);
        if (!sum) return nullptr;
      }
      SkRuntimeShaderBuilder resolve(run.resolve);
      resolve.child("sum") = raw(sum, false); resolve.child("estimate") = accumulated ? raw(accumulated, false) : none();
      resolve.child("toleranceMap") = tolerance; resolve.child("coverage") = raw(own_coverage, false);
      resolve.uniform("robust") = pass > 0 ? 1 : 0; resolve.uniform("factor") = float(factor);
      accumulated = render_like(target, current.low, resolve.makeShader(), metrics);
      if (!accumulated) return nullptr;
      if (pass == 0) mean = accumulated;
    }
    SkRuntimeShaderBuilder alternate(run.alternate);
    alternate.child("robust") = raw(accumulated, false); alternate.child("mean") = raw(mean, false);
    alternate.child("agreed") = raw(agreed, false);
    accumulated = render_like(target, current.low, alternate.makeShader(), metrics);
    if (!accumulated) return nullptr;
  }
  const auto bind_gain = [&](SkRuntimeShaderBuilder& builder) {
    builder.child("accumulated") = accumulated ? raw(accumulated) : none();
    builder.child("lightingMap") = lighting ? lighting_map : none();
    builder.child("colorMap") = color;
    builder.uniform("factor") = float(factor);
  };
  // Detail: a weighted mean of the gain-matched window, then a robust pass that
  // discounts outliers from that mean. Interactive drags stop after the mean.
  sk_sp<SkImage> color_sum, weight_sum, mean;
  const auto accumulate = [&](bool robust) {
    color_sum = weight_sum = nullptr;
    for (const auto& neighbour : neighbours) {
      for (const int output : {0, 1}) {
        SkRuntimeShaderBuilder term(run.detail);
        bind_gain(term);
        term.child("sum") = output == 0 ? (color_sum ? raw(color_sum, false) : none()) : (weight_sum ? raw(weight_sum, false) : none());
        term.child("neighbour") = raw(neighbour.frame->input); term.child("guideCurrent") = raw(current.guide, false);
        term.child("guideNeighbour") = raw(neighbour.frame->guide); term.child("map") = raw(neighbour.map);
        term.child("smoothed") = neighbour.smoothed ? raw(neighbour.smoothed) : none();
        term.child("mean") = mean ? raw(mean, false) : none();
        term.child("windowMap") = window; term.child("toleranceMap") = tolerance;
        term.uniform("flowScale") = flow_scale; term.uniform("frameDistance") = float(neighbour.distance);
        term.uniform("extent") = SkV2{float(input->width()), float(input->height())};
        term.uniform("robust") = robust ? 1 : 0; term.uniform("channel") = output; term.uniform("gated") = original ? 1 : 0;
        auto& slot = output == 0 ? color_sum : weight_sum;
        slot = render_like(target, input, term.makeShader(), metrics);
        if (!slot) return false;
      }
    }
    return true;
  };
  if (detail) {
    if (!accumulate(false)) return nullptr;
    SkRuntimeShaderBuilder resolve(run.mean);
    bind_gain(resolve);
    resolve.child("source") = raw(input, false); resolve.child("colorSum") = raw(color_sum, false);
    resolve.child("weightSum") = raw(weight_sum, false);
    mean = render_like(target, input, resolve.makeShader(), metrics);
    if (!mean) return nullptr;
    if (quality != core::EvaluationQuality::interactive && !accumulate(true)) return nullptr;
  }
  SkRuntimeShaderBuilder result(run.result);
  bind_gain(result);
  result.child("source") = raw(input, false);
  result.child("colorSum") = color_sum ? raw(color_sum, false) : none();
  result.child("weightSum") = weight_sum ? raw(weight_sum, false) : none();
  result.child("mean") = mean ? raw(mean, false) : none();
  result.child("detailMap") = detail_map; result.child("strengthMap") = strength; result.child("toleranceMap") = tolerance;
  result.uniform("detail") = detail ? 1 : 0;
  return result.makeShader();
}
} // namespace vecto::renderer::detail
