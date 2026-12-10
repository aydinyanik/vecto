#include "lens_flare_features_shader.hpp"
#include "skia_working_color.hpp"

#include <algorithm>
#include <numbers>

namespace vecto::renderer::detail {
namespace {
// Shared by every LF-7 feature: the extra uniforms and the helpers the earlier
// functions call once their markers are filled (declared before them).
//   fadeIn: 0 inside the Inner Radius less its softness, rising to 1 at the radius.
//   coneMask: 1 inside the cone, an exponential fade outside it.
//   spectrum: red .. violet over 0..1 at a fixed radiometric sum.
//   rayTint: the ray block at distance r from the centre, t along the element.
constexpr std::string_view kGhostLensSpace = R"(
  // Lens Sweep: a position worked out in circles around the Lens Center, `distance` away along
  // `outward`; the shape's reach along those circles scales by `sweep`.
  float2 ghostLensSpace(float2 q, float2 outward, float sweep, float distance) {
    float2 across = float2(-outward.y, outward.x);
    float2 fromCentre = q + outward * distance;
    float radial = length(fromCentre) - distance;
    float arc = atan(dot(fromCentre, across), dot(fromCentre, outward)) * distance;
    return outward * radial + across * (arc / sweep);
  }
)";

constexpr std::string_view kHelpers = R"(
  uniform float4 rayA[48];
  uniform float4 rayB[48];
  uniform float4 rampA[48];
  uniform float4 rampB[48];
  uniform float4 rampC[48];

  float fadeIn(float r, float inner, float soft) {
    if (inner <= 0.0) return 1.0;
    float start = max(inner - max(soft, px), 0.0);
    return smoothstep(start, inner, r);
  }

  float coneMask(float ang, float4 b) {
    if (b.y >= 3.14159) return 1.0;
    float d = abs(mod(ang - b.x + 3.14159265, 6.2831853) - 3.14159265);
    float outside = max(d - b.y, 0.0);
    float soft = max(b.z, 0.001);
    return exp(-(outside * outside) / (soft * soft));
  }

  // Overlapping smooth lobes (red, green, blue, plus the red of violet) rather than a
  // hue wheel: neighbouring colours blend, so no hue collapses into a thin dark line.
  float3 spectrum(float t) {
    float3 d = (float3(t) - float3(0.08, 0.42, 0.78)) / float3(0.24, 0.2, 0.22);
    float3 c = exp(-d * d);
    float violet = (t - 1.0) / 0.16;
    c.r += 0.2 * exp(-violet * violet);
    return c * (2.0 / max(c.r + c.g + c.b, 0.001));
  }

  float3 rainbowTint(float amount, float t) {
    if (amount == 0.0) return float3(1);
    return mix(float3(1), spectrum(amount > 0.0 ? t : 1.0 - t), abs(amount));
  }

  float3 rampTint(float4 a, float4 b, float4 c, float t) {
    if (b.w < 0.5) return float3(1);
    float u = clamp(t, 0.0, 1.0);
    return u < 0.5 ? mix(a.rgb, b.rgb, 2.0 * u) : mix(b.rgb, c.rgb, 2.0 * u - 1.0);
  }

  float3 rayTint(float r, float t, float ang, float4 ra, float4 rb, float4 r0, float4 r1, float4 r2) {
    return fadeIn(r, ra.x, ra.y) * coneMask(ang, rb) * rampTint(r0, r1, r2, t) * rainbowTint(ra.w, t);
  }

  // A streak's cross-section widened by `widen` with its energy kept. `plateau` blends the
  // Gaussian towards a flat shoulder with clean edges, at the same width and full brightness;
  // the Gaussian left inside keeps a brighter ridge, so the body never reads as a flat fill.
  // A line thinner than a pixel dims rather than aliasing, which is how a piece's point ends.
  float softChannel(float v, float w, float widen, float plateau) {
    float full = max(w, 0.7 * px);
    float wv = full * widen;
    float e = 2.0 * v * v / (wv * wv);
    float shape = plateau > 0.0 ? mix(exp(-e), exp(-e * e * e), plateau) : exp(-e);
    return shape * (w / full) * mix(1.0 / widen, 1.0, plateau);
  }

  float pieceNoise(float cell, float key) {
    return fract(sin(cell * 12.9898 + key * 78.233) * 43758.5453);
  }

  float valueNoise(float t, float key) {
    float cell = floor(t);
    float f = t - cell;
    return mix(pieceNoise(cell, key), pieceNoise(cell + 1.0, key), f * f * (3.0 - 2.0 * f));
  }

  // Which side of the line a stretch of pieces sits on: 0 for those on the line.
  float railOf(float cell, float seed) {
    return step(0.5, pieceNoise(cell, seed + 37.0)) * (2.0 * pieceNoise(cell, seed + 41.0) - 1.0);
  }

  // How far a stretch of pieces sits off the line, in Piece Spreads. One value per stretch, so
  // a piece never bends: it is taken at the stretch's end nearest the light, and a stretch
  // holding the light stays on the line.
  float stretchRail(float cell, float size, float along, float4 b) {
    float nearest = max(abs((cell + 0.5 - b.w) * 2.7 - along) - 1.35, 0.0);
    return smoothstep(0.45, 0.75, b.x * smoothstep(0.4, 1.6, nearest)) * railOf(cell, b.w);
  }

  // A streak's break-up at `u` along it from the light: (brightness, sideways shift, width
  // scale, flatness). `along` and `across`, in pieces, hold the pattern to the lens: two
  // octaves moving opposite ways with `across`, so a light moving across the line re-cuts the
  // pieces. b = (amount, piece size, piece spread, seed). Gaps are where uneven noise falls
  // below a gate, so pieces differ in length and a low amount leaves the line almost whole.
  // Towards a gap the piece narrows to a point and keeps its brightness: 1 - (1 - t)^2 starts
  // as a wedge and joins the full width smoothly, the outline of a lens. Only the faint glow
  // around the line fades, and it reaches a little into the gap. A stretch only changes rail
  // across a forced gap, so no piece steps sideways. Next to the light the amount falls to
  // zero, so the line stays whole there. `edge` is Piece Edge.
  float4 streakPieces(float u, float along, float across, float4 b, float edge) {
    float size = max(b.y, 1.0);
    float amount = b.x * smoothstep(0.4 * size, 1.6 * size, abs(u));
    float t = u / size + along;
    float row = 0.25 * across;
    float noise = 0.65 * valueNoise(t + 3.7 * row, b.w) + 0.35 * valueNoise(2.7 * t - 5.3 * row, b.w + 7.0);
    float gate = mix(-0.2, 0.82, amount);
    // Wider open, longer points: a small piece stays thin instead of becoming a diamond.
    float reach = mix(0.19, 0.08, edge) * (1.0 + 1.5 * amount);
    float taper = clamp((noise - gate) / reach, 0.0, 1.0);
    float gain = smoothstep(gate - 0.16, gate + 0.01, noise);
    gain *= mix(1.0, 0.75 + 0.5 * valueNoise(1.3 * t, b.w + 23.0), min(amount * 1.5, 1.0));
    float width = mix(1.0, 0.6 + 0.8 * valueNoise(0.9 * t, b.w + 53.0), amount);
    float stretch = t / 2.7 + b.w;
    float cell = floor(stretch);
    float f = stretch - cell;
    float rail = stretchRail(cell, size, along, b);
    float other = stretchRail(f < 0.5 ? cell - 1.0 : cell + 1.0, size, along, b);
    float change = min(12.0 * abs(rail - other), 1.0);
    float forced = clamp(min(f, 1.0 - f) / 0.16, 0.0, 1.0);
    taper *= mix(1.0, forced, change);
    gain *= mix(1.0, smoothstep(0.0, 0.5, forced), change);
    // The point stays soft: only a piece's full body takes the flat shoulder.
    float lens = taper * (2.0 - taper);
    return float4(gain, b.z * rail, width * lens, edge * smoothstep(0.2, 0.7, amount) * lens);
  }

  // One radial streak of a ring: `cell` around the circle, the pixel `g` cells past its start
  // and `off` from the ring along the radius. Each has its own width, reach, radial shift,
  // brightness and place in the spectrum. Too fine to resolve, it becomes its average.
  // m = (key, thickness, phase): Streak Motion turns each streak's phase in a direction of its
  // own over the light's move, so a move in any direction changes most of them, smoothly.
  float3 ringStreak(float cell, float g, float r, float off, float count, float reach, float rainbow, float4 m,
                    float key, float response) {
    cell = mod(cell, count);
    float reachRoll = pieceNoise(cell, key + 3.0);
    float sideRoll = pieceNoise(cell, key + 4.0);
    float bright = pieceNoise(cell, key + 5.0);
    float wave = 0.0;
    float drift = 0.0;
    if (response > 0.0) {
      float turn = dot(m.zw, float2(reachRoll, sideRoll) - 0.5) + 6.2831853 * bright;
      wave = response * sin(turn);
      drift = response * cos(turn);
    }
    float width = min((0.08 + 0.14 * pieceNoise(cell, key + 1.0)) * m.y, 0.6);
    float center = 0.5 + (pieceNoise(cell, key + 2.0) - 0.5) * max(1.0 - 4.0 * width, 0.0) + 0.15 * drift;
    float d = (g - center) / width;
    float detail = smoothstep(1.0, 3.0, 6.2831853 * r / count / px);
    float across = mix(0.886 * width, exp(-d * d), detail);
    float len = reach * (0.3 + 0.7 * reachRoll) * (1.0 + 0.3 * drift);
    float rr = (off - reach * 0.35 * (sideRoll - 0.5)) / max(len, px);
    float hue = 0.5 + 0.5 * off / max(reach, px) + 0.55 * detail * (pieceNoise(cell, key + 6.0) - 0.5);
    return rainbowTint(rainbow, clamp(hue, 0.0, 1.0)) *
           (across * exp(-2.5 * rr * rr) * (0.2 + 1.3 * bright * bright) * (1.0 + wave));
  }

  // One layer of a ring's streaks: `count` around the circle, at `ang` radians. The two cells
  // nearest the pixel carry it, so a streak wider than its cell shows no seam at the edge.
  // Thicker streaks close the gaps between them with their energy kept.
  float3 streakLayer(float ang, float r, float off, float count, float reach, float rainbow, float4 m, float key,
                     float response) {
    float c = (ang / 6.2831853 + 0.5) * count;
    float left = floor(c - 0.5);
    float3 both = ringStreak(left, c - left, r, off, count, reach, rainbow, m, key, response) +
                  ringStreak(left + 1.0, c - left - 1.0, r, off, count, reach, rainbow, m, key, response);
    return both / sqrt(max(m.y, 1.0));
  }

  // A ghost body from its centre (t 0) to its rim (t 1): Fill Gradient 0.45 is the
  // earlier 0.55 + 0.45 t^2; 1 lights only the rim side, -1 only the centre.
  float fillProfile(float t, float gradient) {
    float t2 = t * t;
    return gradient >= 0.0 ? mix(1.0, t2, gradient) : mix(1.0, 1.0 - t2, -gradient);
  }
)";

constexpr std::string_view kGlowShape = R"(
        if (f.w != 0.0) {
          float gc = cos(f.w);
          float gs = sin(f.w);
          e = float2((gc * q.x + gs * q.y) / f.y, gc * q.y - gs * q.x);
        })";

constexpr std::string_view kStreakShape = R"(
        float4 sx = ring[i];)";

constexpr std::string_view kStreakAcross = R"(
        float plateau = 0.0;
        if (axis[i].x > 0.0) {
          float4 cut = streakPieces(u, extra[i].x * (c * g.x + s * g.y), extra[i].x * (c * g.y - s * g.x), axis[i],
                                    extra[i].z);
          along *= cut.x;
          v -= cut.y;
          w *= cut.z;
          plateau = cut.w;
        }
        if (extra[i].y > 0.0 && dirtMode != 0) {
          // Read on the line itself, averaged along it over uneven steps: one speck of dust
          // would otherwise mark the streak's whole width as a stripe.
          float2 dir = float2(c, s) * max(40.0, 8.0 * T);
          float2 on = g.xy + float2(c, s) * u;
          float grit = (maskAt(on - dir) + maskAt(on - 0.37 * dir) + maskAt(on) + maskAt(on + 0.41 * dir) +
                        maskAt(on + dir)) / 5.0;
          along *= mix(1.0, 0.25 + 1.5 * grit, extra[i].y);
        }
        float widen = 1.0 + 3.0 * rayA[i].z;
        across = float3(softChannel(v + sx.y, w * (1.0 - f.w), widen, plateau), softChannel(v, w, widen, plateau),
                        softChannel(v - sx.y, w * (1.0 + 2.0 * f.w), widen, plateau));)";

constexpr std::array<LensFlareShaderCode, 26> kCode{{
    // The last Fog read of this pixel: (1 / size, drift, value). Fans read the same air.
    {"$LF7_FOG_SETUP$", R"(    float3 fogRead = float3(-1.0);
)"},
    {"$LF7_HELPERS$", kHelpers},
    {"$LF7_LENS_SPACE$", kGhostLensSpace},
    // Ghosts: Fill Gradient.
    {"$LF7_GHOST_PARAMS$", ", float fillShape"},
    {"$LF7_GHOST_BODY$", R"(
    body = r.y * bodyGain * smoothstep(soft, -soft, sd) * mix(fillProfile(clamp(rr / R, 0, 1), fillShape), 1.0, melt);)"},
    {"$LF7_GHOST_ARGS$", ", g.w"},
    // Lens Sweep, with the same reach as lens_flare_ghost_shape_reach before the costlier
    // circles. Ghost aspect is never above 1, so a point this far out is out in every case.
    {"$LF7_GHOST_SPACE$", R"(
        float2 lensShape = rayA[i].xy;
        if (lensShape.y > 0.0) {
          float reach = limit * max(lensShape.x, 1.0) * 1.8;
          if (dot(q, q) > reach * reach) continue;
          local = ghostLensSpace(q, a.xy, lensShape.x, lensShape.y);
        })"},
    // Glow: the turned ellipse, then its hole, ramp and rainbow over the radius.
    {"$LF7_GLOW_SHAPE$", kGlowShape},
    {"$LF7_GLOW_TINT$", " * rayTint(r, r / H, 0.0, rayA[i], float4(0.0, 4.0, 0.0, 0.0), rampA[i], rampB[i], rampC[i])"},
    // Streak: Offset, Asymmetry, Glow Width, Chromatic Split, Ray Softness, ray block.
    {"$LF7_STREAK_SHAPE$", kStreakShape},
    {"$LF7_STREAK_ALONG$", R"(
        au = abs(u) / (L * max(u >= 0.0 ? 1.0 + sx.w : 1.0 - sx.w, 0.001));)"},
    {"$LF7_STREAK_GLOW$", R"(
        glow = max(T * sx.z, 2.0 * px);)"},
    {"$LF7_STREAK_REACH$", " + sx.y + axis[i].z"},
    {"$LF7_STREAK_ACROSS$", kStreakAcross},
    {"$LF7_STREAK_TINT$", " * rayTint(abs(u), au, atan(q.y, q.x), rayA[i], rayB[i], rampA[i], rampB[i], rampC[i])"},
    // Hoop: Arc Softness.
    {"$LF7_RING_PARAMS$", ", float arcSoft, float4 st, float4 stMotion, float stResponse"},
    {"$LF7_RING_REACH$", " + (st.x > 0.0 ? st.z : 0.0)"},
    {"$LF7_RING_BODY$", R"(    if (st.x > 0.0) {
      float ang = atan(e.y, e.x) - (x.x > 0.5 ? atan(a.y, a.x / f.y) : 0.0);
      float off = r - R;
      float3 painted = 1.6 * (streakLayer(ang, r, off, st.y, st.z, st.w, stMotion, stMotion.x, stResponse) +
                              streakLayer(ang, r, off, max(floor(st.y * 0.31), 3.0), st.z, st.w, stMotion,
                                          stMotion.x + 17.0, stResponse));
      return mix(line + haze, painted, st.x) * window;
    }
)"},
    {"$LF7_RING_FEATHER$", R"(
      feather = 0.12 + 0.3 * arcSoft;)"},
    // Star rays: Ray Softness, Thickness Jitter, Complexity, ray block (the core
    // keeps its look).
    {"$LF7_RAY_PARAMS$", ", float soft"},
    {"$LF7_RAY_SOFT$", R"(
    wv *= 1.0 + 3.0 * soft;)"},
    {"$LF7_STAR_PARAMS$", ", float4 ra, float4 rb, float4 r0, float4 r1, float4 r2"},
    {"$LF7_STAR_SETUP$", R"(
    float core = value;
    value = 0.0;)"},
    {"$LF7_STAR_SOFT$", ", ra.z"},
    {"$LF7_STAR_WIDTH$", R"(
      w = W * max(1.0 + rb.w * (1.4 * hash11(id * 3.77 + x.x * 0.13 + 9.0) - 0.4), 0.05);)"},
    {"$LF7_STAR_TIER$", R"(
      reach *= 1.0 - r0.w * (mod(id, 2.0) > 0.5 ? 0.55 : mod(id, 4.0) > 1.5 ? 0.25 : 0.0);)"},
}};

// The final return of starRadiance (separate: its marker sits on the return line).
constexpr LensFlareShaderCode kStarReturn{
    "$LF7_STAR_RETURN$", " * rayTint(r, along, atan(e.y, e.x), ra, rb, r0, r1, r2) + float3(core)"};

const std::array<LensFlareShaderCode, kCode.size() + 1> kAllCode = [] {
  std::array<LensFlareShaderCode, kCode.size() + 1> all{};
  std::copy(kCode.begin(), kCode.end(), all.begin());
  all.back() = kStarReturn;
  return all;
}();

constexpr std::string_view kFunctions = R"(
  // Chroma Fan: a spectral wedge out to its length inside the cone, fading in over the
  // inner radius and out exponentially (faster with taper); the spectrum runs across
  // the wedge (its order by the rainbow's sign), white near its point and dispersing
  // outwards, brightest along its middle; the ramp runs along it. Fog breaks its light up
  // with the noise in the air, which stays put in the scene while the light moves;
  // x4 = (fog, 1 / fog size, drift, -). The gain averages about 1, so Fog keeps brightness.
  float3 fanRadiance(float2 p, float2 q, float4 g, float4 f, float4 ra, float4 rb, float4 r0, float4 r1, float4 r2,
                     float4 x4, inout float3 fogRead) {
    float r = length(q);
    float L = max(g.z, px);
    if (r >= L) return float3(0);
    float ang = atan(q.y, q.x);
    float mask = coneMask(ang, rb);
    if (mask < 0.0001) return float3(0);
    float d = mod(ang - rb.x + 3.14159265, 6.2831853) - 3.14159265;
    float across = rb.y >= 3.14159 ? fract(d / 6.2831853 + 0.5) : clamp(0.5 + 0.5 * d / max(rb.y, 0.001), 0.0, 1.0);
    float along = r / L;
    float radial = exp(-(1.5 + 4.5 * f.x) * along) * (1.0 - smoothstep(0.7, 1.0, along)) * fadeIn(r, ra.x, ra.y);
    float disperse = smoothstep(0.0, 0.6, along);
    float middle = 2.0 * across - 1.0;
    float body = 1.0 - 0.45 * middle * middle;
    if (x4.x > 0.0) {
      if (fogRead.x != x4.y || fogRead.y != x4.z)
        fogRead = float3(x4.y, x4.z, float(fog.eval((p + float2(x4.z, 0.0)) * x4.y).r));
      body *= mix(1.0, 2.0 * smoothstep(0.25, 0.75, fogRead.z), x4.x);
    }
    return rainbowTint(ra.w * disperse, across) * rampTint(r0, r1, r2, along) * (radial * mask * body);
  }

)";

constexpr std::string_view kBranch = R"(      } else if (k.w > 4.5) {
        float4 x4 = extra[i];
        float3 value = k.w < 5.5 ? ringRadiance(q, g, f, axis[i], x4, ring[i].x, rayA[i], rayB[i], rampC[i].w)
                     : k.w < 6.5 ? starRadiance(q, g, f, ring[i], x4, rayA[i], rayB[i], rampA[i], rampB[i], rampC[i])
                     : k.w < 7.5 ? causticRadiance(q, g, f, ring[i])
                                 : fanRadiance(p, q, g, f, rayA[i], rayB[i], rampA[i], rampB[i], rampC[i], x4, fogRead);
        sum += k.rgb * value;
)";
} // namespace

std::span<const LensFlareShaderCode> lens_flare_feature_code() noexcept { return kAllCode; }
std::string_view lens_flare_feature_branch() noexcept { return kBranch; }
std::string_view lens_flare_ghost_lens_space_code() noexcept { return kGhostLensSpace; }
std::string_view lens_flare_feature_functions() noexcept { return kFunctions; }

void pack_lens_flare_features(const core::LensFlareInstance& instance, std::size_t slot, SkV4& geo, SkV4& form,
                              SkV4& ring, SkV4& axis, SkV4& extra, LensFlareFeatureArrays& arrays) noexcept {
  const auto value = [](double v) { return float(v); };
  constexpr double full = 2. * std::numbers::pi - 1e-6;
  arrays.ray_a[slot] = {value(instance.inner), value(instance.inner_softness), value(instance.ray_softness),
                        value(std::clamp(instance.rainbow, -1., 1.))};
  const float half = instance.cone_spread >= full ? 4.f : value(.5 * std::max(instance.cone_spread, 0.));
  arrays.ray_b[slot] = {value(instance.cone_direction), half, value(instance.cone_softness),
                        value(instance.thickness_jitter)};
  SkColor4f ramp[3]{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}};
  const bool ramped = instance.ramp.size() >= 3;
  if (ramped)
    for (std::size_t i = 0; i < 3; ++i) ramp[i] = working_color(instance.ramp[i]);
  arrays.ramp_a[slot] = {ramp[0].fR, ramp[0].fG, ramp[0].fB, value(instance.complexity)};
  arrays.ramp_b[slot] = {ramp[1].fR, ramp[1].fG, ramp[1].fB, ramped ? 1.f : 0.f};
  arrays.ramp_c[slot] = {ramp[2].fR, ramp[2].fG, ramp[2].fB, 0};
  switch (instance.kind) {
    case core::LensFlareInstanceKind::fan:
      extra = {value(instance.fog), value(1. / std::max(instance.fog_size, 1.)), value(instance.fog_shift), 0};
      break;
    case core::LensFlareInstanceKind::streak:
      ring = {0, value(instance.split), value(instance.glow_width), value(instance.asymmetry)};
      axis = {value(instance.break_up), value(instance.break_size), value(instance.break_spread), value(instance.seed)};
      extra.x = value(instance.break_slide);
      extra.z = value(std::clamp(instance.break_edge, 0., 1.));
      break;
    case core::LensFlareInstanceKind::ring:
      ring.x = value(instance.arc_softness);
      arrays.ray_a[slot] = {value(instance.streaks), float(instance.streak_count), value(instance.streak_length),
                            value(std::clamp(instance.streak_rainbow, -1., 1.))};
      arrays.ray_b[slot].x = value(instance.seed);
      arrays.ray_b[slot].y = value(std::max(instance.streak_thickness, .01));
      arrays.ray_b[slot].z = value(instance.streak_phase.x);
      arrays.ray_b[slot].w = value(instance.streak_phase.y);
      arrays.ramp_c[slot].w = value(instance.streak_response);
      break;
    case core::LensFlareInstanceKind::ghost:
      geo.w = value(instance.fill_gradient);
      arrays.ray_a[slot] = {value(instance.lens_sweep), value(instance.lens_distance), 0, 0};
      break;
    case core::LensFlareInstanceKind::glow:
      form.w = value(instance.angle);
      break;
    default:
      break;
  }
}
} // namespace vecto::renderer::detail
