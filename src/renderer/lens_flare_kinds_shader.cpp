#include "lens_flare_kinds_shader.hpp"

#include <algorithm>

namespace vecto::renderer::detail {
namespace {
// Packing (artboard units; `px` is one device pixel):
//   ring    geo = (centre, radius, width)       form = (softness, aspect, -, chroma)
//           axis = (direction to the light, arc start, arc end)
//           extra = (arc, side falloff, direction of the faded side)
//   star    geo = (centre, ray length, ray half width)
//           form = (core radius, aspect, rotation, taper)
//           ring = (fine rays, spikes, spike gain, length jitter)  extra = (seed, phase, ray motion)
//   caustic geo = (centre, radius, line half width)
//           form = (depth, aspect, facing angle, chroma)   ring = (folds, fill, softness, -)
// The $LF7_*$ markers are empty here; the LF-7 variant fills them
// (lens_flare_features_shader.hpp).
// Every falloff is exponential; thin lines keep at least a pixel of width with their
// energy preserved, as the streak does.
constexpr std::string_view kFunctions = R"(
  float hash11(float n) {
    return fract(sin(n * 12.9898 + 4.1414) * 43758.5453);
  }

  // Ring and Hoop: a thin circle with a soft exponential haze, red outside and blue
  // inside; a Hoop keeps the arc from axis.z to axis.w around the direction to the
  // light, fading out past its ends.
  float3 ringRadiance(float2 q, float4 g, float4 f, float4 a, float4 x$LF7_RING_PARAMS$) {
    float2 e = float2(q.x / f.y, q.y);
    float r = length(e);
    float R = max(g.z, px);
    float W = max(g.w, px);
    float soft = W * (1.0 + 8.0 * f.x);
    float spread = f.w * (0.6 * W + 0.03 * R);
    if (abs(r - R) > spread + 8.0 * soft + 2.0 * px$LF7_RING_REACH$) return float3(0);
    float window = 1.0;
    if (x.x > 0.5) {
      // Wrap the angle around the arc's own middle, not around the light: an
      // asymmetric arc otherwise jumps at the far side and cuts off hard there.
      float rel = atan(e.y, e.x) - atan(a.y, a.x / f.y);
      rel = mod(rel - 0.5 * (a.z + a.w) + 3.14159265, 6.2831853) - 3.14159265;
      float outside = max(abs(rel) - 0.5 * (a.w - a.z), 0.0);
      float feather = 0.12 + 0.3 * f.x;$LF7_RING_FEATHER$
      window = exp(-(outside * outside) / (feather * feather));
      if (window < 1e-4) return float3(0);
    }
    float3 d = float3(r - (R + spread), r - R, r - (R - spread));
    float3 line = exp(-(d * d) / (W * W));
    float3 haze = 0.15 * exp(-abs(d) / soft);
    if (x.y > 0.0) {
      // Side Falloff: an exponential fade towards the side away from the light.
      float t = 0.5 + 0.5 * dot(q, x.zw) / max(length(q), px);
      window *= exp(-4.0 * x.y * t * t);
    }
$LF7_RING_BODY$    return (line + haze) * window;
  }

  // One ray along local angle t (from its centre line) at radius r: Gaussian across,
  // narrowing with `taper` along the ray; softRay is its exponential glow.
  float starRay(float r, float t, float W, float taper, float along$LF7_RAY_PARAMS$) {
    float across = r * abs(sin(t));
    float w = max(W * (1.0 - taper * along), 0.0);
    float wv = max(w, 0.7 * px);$LF7_RAY_SOFT$
    return exp(-2.0 * across * across / (wv * wv)) * (w / wv);
  }
  float softRay(float r, float t, float w) {
    return exp(-r * abs(sin(t)) / max(w, px));
  }

  // Starburst, Glint, Sparkle and Shimmer: principal spikes plus fine rays whose
  // lengths and widths vary per ray (lengths moving smoothly with the phase), around
  // an optional core.
  float3 starRadiance(float2 q, float4 g, float4 f, float4 s, float4 x$LF7_STAR_PARAMS$) {
    float2 e = float2(q.x / f.y, q.y);
    float r = length(e);
    float L = max(g.z, px);
    float W = max(g.w, 0.0);
    float value = 0.0;
    if (f.x > 0.0) value += 1.6 * exp(-r * r / (f.x * f.x));
    if (r >= L) return float3(value);
    float along = r / L;
    float ang = atan(e.y, e.x) - f.z;$LF7_STAR_SETUP$
    if (s.y >= 1.0) {
      float sector = 6.2831853 / s.y;
      float t = mod(ang + 0.5 * sector, sector) - 0.5 * sector;
      float decay = exp(-2.6 * along) * (1.0 - smoothstep(0.6, 1.0, along));
      value += s.z * (starRay(r, t, 1.5 * W, f.w, along$LF7_STAR_SOFT$) + 0.2 * softRay(r, t, 5.0 * W)) * decay;
    }
    if (s.x >= 1.0) {
      float sector = 6.2831853 / s.x;
      float slot = floor(ang / sector + 0.5);
      float t = ang - slot * sector;
      float id = mod(slot, s.x);
      float cell = floor(x.y);
      float u = x.y - cell;
      u = u * u * (3.0 - 2.0 * u);
      float base = id * 1.37 + x.x * 0.731;
      float h = mix(hash11(base + cell * 17.13), hash11(base + (cell + 1.0) * 17.13), u);
      float bright = 0.35 + 0.65 * hash11(id * 2.91 + x.x * 0.317 + 5.0);
      if (x.z != 0.0 || x.w != 0.0) {
        // Ray Motion: every ray reads the light's offset along its own direction, so
        // its length and brightness change on their own as the light moves (the static
        // rays above stay untouched when there is no motion).
        float2 lean = float2(hash11(id * 5.17 + x.x * 0.71 + 3.0), hash11(id * 8.31 + x.x * 0.37 + 7.0)) - 0.5;
        float phase = x.y + 2.0 * dot(x.zw, lean);
        float mcell = floor(phase);
        float mu = phase - mcell;
        mu = mu * mu * (3.0 - 2.0 * mu);
        h = mix(hash11(base + mcell * 17.13), hash11(base + (mcell + 1.0) * 17.13), mu);
        float shine = 1.5 * dot(x.zw, float2(lean.y, -lean.x));
        float bcell = floor(shine);
        float bu = shine - bcell;
        bu = bu * bu * (3.0 - 2.0 * bu);
        float glowSeed = id * 2.91 + x.x * 0.317 + 5.0;
        bright = 0.35 + 0.65 * mix(hash11(glowSeed + bcell * 23.7), hash11(glowSeed + (bcell + 1.0) * 23.7), bu);
      }
      float w = W * (0.6 + 1.4 * hash11(id * 3.77 + x.x * 0.13 + 9.0));$LF7_STAR_WIDTH$
      float reach = mix(1.0, 0.12 + 0.88 * h, s.w);$LF7_STAR_TIER$
      float a = along / max(reach, 0.05);
      if (a < 1.0) {
        float decay = exp(-4.0 * a) * (1.0 - smoothstep(0.4, 1.0, a));
        value += bright * (starRay(r, t, w, 0.85, a$LF7_STAR_SOFT$) + 0.12 * softRay(r, t, 4.0 * w)) * decay;
      }
    }
    return float3(value)$LF7_STAR_RETURN$;
  }

  // Caustic: a bright line folded into `folds` outward cusps (concave between them,
  // `depth` deep) that concentrates light at its cusps, the one facing the light
  // brightest, with a soft haze and an optional fill.
  float3 causticRadiance(float2 q, float4 g, float4 f, float4 c) {
    float2 e = float2(q.x / f.y, q.y);
    float r = length(e);
    float R = max(g.z, px);
    float W = max(g.w, 0.7 * px);
    if (r > R * (1.0 + 0.06 * f.w + 0.4 * c.z) + 12.0 * W + 2.0 * px) return float3(0);
    float ang = atan(e.y, e.x) - f.z;
    float fold = sin(0.5 * c.x * ang);
    float bend = abs(fold);
    float rho = max(R * (1.0 - f.x * bend), px);
    // Radial distance to the curve, corrected towards its normal distance.
    float slope = R * f.x * 0.5 * c.x * abs(cos(0.5 * c.x * ang)) / max(r, px);
    float normal = inversesqrt(1.0 + slope * slope);
    float spread = 0.06 * f.w * R;
    float3 d = float3(r - (rho + spread), r - rho, r - (rho - spread)) * normal;
    float cusp = 0.3 + 0.7 * pow(1.0 - bend, 6.0);
    float facing = 0.6 + 0.4 * cos(ang);
    float wv = max(W, 0.7 * px);
    float3 line = 1.6 * exp(-(d * d) / (wv * wv)) * (W / wv) * cusp;
    float3 haze = 0.25 * exp(-abs(d) / (3.0 * W + 0.2 * R * c.z));
    float inner = r / rho;
    float3 body = c.y * smoothstep(float3(W), float3(-W), d) * (0.2 + 0.8 * inner * inner);
    return (line + haze + body) * facing;
  }

)";

constexpr std::string_view kBranch = R"(      } else if (k.w > 4.5) {
        float4 x4 = extra[i];
        float3 value = k.w < 5.5 ? ringRadiance(q, g, f, axis[i], x4)
                     : k.w < 6.5 ? starRadiance(q, g, f, ring[i], x4)
                                 : causticRadiance(q, g, f, ring[i]);
        sum += k.rgb * value;
)";
} // namespace

std::string_view lens_flare_kind_functions() noexcept { return kFunctions; }
std::string_view lens_flare_kind_branch() noexcept { return kBranch; }

void pack_lens_flare_kind(const core::LensFlareInstance& instance, SkV4& form, SkV4& ring, SkV4& axis,
                          SkV4& extra) noexcept {
  const auto value = [](double v) { return float(v); };
  const float aspect = value(std::max(instance.aspect, 1e-3));
  switch (instance.kind) {
    case core::LensFlareInstanceKind::ring:
      form = {value(instance.softness), aspect, 0, value(std::min(instance.chroma, 1.))};
      axis = {value(instance.axis.x), value(instance.axis.y), value(instance.arc_start), value(instance.arc_end)};
      extra = {instance.arc ? 1.f : 0.f, value(instance.side), value(instance.side_axis.x), value(instance.side_axis.y)};
      break;
    case core::LensFlareInstanceKind::star:
      form = {value(instance.halo), aspect, value(instance.angle), value(std::clamp(instance.shape, 0., 1.))};
      ring = {float(instance.rays), float(instance.spikes), value(instance.spike_gain), value(instance.jitter)};
      extra = {value(instance.seed), value(instance.phase), value(instance.motion.x), value(instance.motion.y)};
      break;
    case core::LensFlareInstanceKind::caustic:
      form = {value(instance.shape), aspect, value(instance.angle), value(std::min(instance.chroma, 1.))};
      ring = {float(instance.rays), value(instance.fill), value(instance.softness), 0};
      break;
    default:
      break;
  }
}
} // namespace vecto::renderer::detail
