#include "skia_lens_flare.hpp"
#include "skia_lens_flare_dirt.hpp"
#include "lens_flare_batches.hpp"
#include "lens_flare_features_shader.hpp"
#include "lens_flare_kinds_shader.hpp"
#include "skia_lens_flare_occlusion.hpp"
#include "skia_lens_flare_spots.hpp"
#include "skia_lens_flare_image_ghost.hpp"
#include "skia_lens_flare_textures.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkBlendMode.h"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// Instances are evaluated in artboard units; `px` is one device pixel in those
// units, so narrow streaks and ghost rims keep at least a pixel of antialiased
// width with their energy preserved. Packing per kind:
//   disc   geo = (centre, radius, -)
//   glow   geo = (centre, core radius, halo radius)   form = (halo, aspect, falloff, -)
//                                                      extra = (-, dirt influence, -, -)
//   streak geo = (centre, half length, half width)    form = (taper, -, angle, chroma)
//   ghost  geo = (centre, radius, -)                   form = (roundness, aspect, angle, chroma)
//                                                      ring = (edge, fill, softness, blades)
//          axis = (outward direction, rim clip, clip softness)
//          tint2 = (outer coating colour x energy, side falloff)
//          extra = (hot core, dirt influence, phase, edge wobble)
// tint = (linear colour x energy, kind). Radiance accumulates unclamped in linear
// light; alpha is the luminance coverage.
//
// The lens-surface mask (`dirt`, artboard units) modulates glow haze and ghost
// fills by their Dirt Influence; Lens Dirt elements (`dirtTint`/`dirtShape`) show
// it where light falls on the lens: the flare's own radiance at the pixel plus, by
// Spread, its forward scattering (`scatterNear`/`scatterWide`: the radiance blurred at
// low resolution over the frame grown by half on each side, peak-normalised by
// `scatterGain`). That light scales the Contrast-shaped mask (Reveal); `dirtGloss`
// adds the Highlights: line-like dirt (the mask's local direction, from a 3x3 tap
// grid `maskStep` apart) glints where it runs across the direction to the light, the
// light at `lightPos` falling off by Reach, or with many lights (`glossFromScatter`)
// their scattered radiance and its gradient. Veil adds a haze from the scattering
// near the light and softens the input towards `blurred` under lit dirt; Chromatic
// Spread turns each colour's glint angle apart (fringe).
//   dirtShape = (reveal, contrast, occlusion response, -)
//   dirtOptics = (spread, veil, chromatic spread, -)
//   dirtGloss = (highlights, sharpness, reach, -)
// With more instances than one batch the earlier batches arrive as `energy` and the
// last pass adds the dirt.
//
// The $OCCLUSION_*$ markers are empty in the plain variant, which is used whenever
// nothing occludes the light. The occluded variant reads the light's visibility V
// and visible centroid from a 1x1 image (lens_flare_visibility) and scales every
// instance and Lens Dirt element by V^response; a glow or the light's disc moves
// towards the visible part of the disc by (1 - V) of the centroid offset.
//   occlusion = (response exponent, moves with the visible centroid, -, -)
constexpr const char* kLensFlare = R"(
  uniform shader image;
  uniform shader dirt;
  uniform shader energy;
  uniform shader scatterNear;
  uniform shader scatterWide;
  uniform shader blurred;
  uniform shader fog;
  uniform int useImage;
  uniform int useBlurred;
  uniform int useEnergy;
  uniform int dirtMode;
  uniform int count;
  uniform int dirtCount;
  uniform float px;
  uniform float3 light;
  uniform float4 dirtFrame;
  uniform float4 dirtTint[4];
  uniform float4 dirtShape[4];
  uniform float4 dirtOptics[4];
  uniform float4 dirtGloss[4];
  uniform float2 lightPos;
  uniform float maskStep;
  uniform int glossFromScatter;
  uniform float2 scatterGain;
  uniform float veilGain;
  uniform float4 geo[48];
  uniform float4 form[48];
  uniform float4 ring[48];
  uniform float4 tint[48];
  uniform float4 axis[48];
  uniform float4 tint2[48];
  uniform float4 extra[48];$LF7_LENS_SPACE$$LF7_HELPERS$
$OCCLUSION_UNIFORMS$

  const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

  float maskAt(float2 p) {
    half4 c = dirt.eval(p);
    return dirtMode == 1 ? float(c.a) : dot(float3(c.rgb), kLuma);
  }

  // Thin bright lines in the mask at scale h, from the Hessian of a 3x3 tap grid h
  // apart: across a line the mask curves down strongly (the most negative eigenvalue)
  // and along it hardly at all. Returns the line's doubled-angle direction (the
  // larger eigenvalue's eigenvector) and its strength: how much more it curves across
  // than along, so specks (curving the same both ways) and the soft edges of smudges
  // give none. A grain of dust a few texels wide is never quite round, so it must also
  // hardly curve along its length, or grains light up as dashes around the light.
  float3 maskLine(float2 p, float h, float e) {
    float a = maskAt(p + float2(-h, -h));
    float b = maskAt(p + float2(0, -h));
    float c = maskAt(p + float2(h, -h));
    float d = maskAt(p + float2(-h, 0));
    float f = maskAt(p + float2(h, 0));
    float g = maskAt(p + float2(-h, h));
    float i = maskAt(p + float2(0, h));
    float j = maskAt(p + float2(h, h));
    float hxx = d + f - 2.0 * e;
    float hyy = b + i - 2.0 * e;
    float hxy = 0.25 * (a + j - c - g);
    float2 axis = float2(hxx - hyy, 2.0 * hxy);
    float radius = 0.5 * length(axis);
    float low = 0.5 * (hxx + hyy) - radius;
    float high = 0.5 * (hxx + hyy) + radius;
    float strength = max(-low - abs(high), 0.0);
    strength *= smoothstep(0.4, 0.1, abs(high) / max(-low, 1e-6));
    return float3(radius > 1e-6 ? axis / (2.0 * radius) : float2(0), strength);
  }

  // The aperture outline at local direction e: polygon blades and Edge Wobble as a
  // radius factor, evaluated once per pixel and shared by the three colour channels.
  float apertureScale(float2 e, float4 f, float4 r, float4 x) {
    if (r.w < 3.0 && x.w <= 0.0) return 1.0;
    float ang = atan(e.y, e.x);
    float scale = 1.0;
    if (r.w >= 3.0) {
      float sector = 6.2831853 / r.w;
      float t = mod(ang - f.z + 0.5 * sector, sector) - 0.5 * sector;
      scale = mix(cos(t) / cos(0.5 * sector), 1.0, f.x);
    }
    if (x.w > 0.0)
      scale *= 1.0 + x.w * 0.06 * (0.55 * sin(2.0 * ang + x.z) + 0.3 * sin(3.0 * ang + 1.7 * x.z) +
                                   0.15 * sin(5.0 * ang + 2.9 * x.z));
    return scale;
  }

  // One colour channel of a ghost at local position e (aspect-corrected, ghost
  // centre at the origin): aperture body and edge, both clipped by the lens rim, a
  // circle 1.15 radii wide sitting `clip` radii away from the Lens Center (`dir`
  // points towards the centre). The rim is out of focus, so its edge is soft by Clip
  // Softness; with Side Falloff the sharp aperture edge survives on the outer side only.
  // Softness stays gentle for most of its range; near 100 % the edge reaches from the centre
  // to twice the radius, and the rim and the rim clip melt with it, leaving a defocused blob.
  float ghostChannel(float2 e, float R, float2 dir, float scale, float4 r, float4 a, float bodyGain, float side$LF7_GHOST_PARAMS$) {
    float rr = length(e) * scale;
    float melt = pow(r.z, 6.0);
    float soft = max((0.35 * r.z + 0.65 * melt) * R, px);
    float sd = rr - R;
    float body = r.y * bodyGain * smoothstep(soft, -soft, sd) * mix(0.55 + 0.45 * pow(clamp(rr / R, 0, 1), 2), 1.0, melt);$LF7_GHOST_BODY$
    float crispWidth = 0.03 + 0.12 * r.z;
    float rimWidth = max(R * (crispWidth + 0.4 * melt), px);
    float along = clamp(dot(e, dir) / R, -1.0, 1.0);
    float edge = r.x * crispWidth / (crispWidth + 0.4 * melt) * exp(-(sd * sd) / (rimWidth * rimWidth)) *
        mix(1.0, smoothstep(0.8, -0.6, along), side) * mix(1.0, smoothstep(soft, -soft, sd), melt);
    float rsoft = max((0.06 + 0.5 * a.w + 0.7 * melt) * R, px);
    float lens = length(e + dir * (a.z * R)) - (1.12 * R + rsoft);
    return (body + edge) * smoothstep(rsoft, -rsoft, lens);
  }

  float streakChannel(float v, float w) {
    float wv = max(w, 0.7 * px);
    return exp(-2.0 * v * v / (wv * wv)) * (w / wv);
  }

$EXTENDED_FUNCTIONS$  half4 main(float2 p) {
    float3 sum = float3(0);
$LF7_FOG_SETUP$$OCCLUSION_SETUP$
    for (int i = 0; i < 48; ++i) {
      if (i >= count) break;
      float4 g = geo[i];
      float4 f = form[i];
      float4 k = tint[i];
$OCCLUSION_INSTANCE$
      float2 q = p - g.xy;$SPOT_SCALE$
      if (k.w < 0.5) {
        float r = length(q);
        float R = max(g.z, px);
        if (r > R * 3.0 + 2.0 * px) continue;
        float disc = clamp((R - r) / max(px, R * 0.35) + 0.5, 0, 1);
        sum += k.rgb * (2.0 * disc + 1.5 * exp(-1.5 * r * r / (R * R)));
      } else if (k.w < 1.5) {
        float2 e = float2(q.x / f.y, q.y);$LF7_GLOW_SHAPE$
        float r = length(e);
        float C = max(g.z, 0.5 * px);
        float H = max(g.w, px);
        if (r >= H && r >= C * 4.0) continue;
        // Every glow term decays exponentially. The window only removes the last
        // residue near the halo radius, so it never shapes the visible falloff.
        float window = 1.0 - smoothstep(0.7 * H, H, r);
        float core = exp(-1.2 * r * r / (C * C));
        float tail = exp(-0.45 * r / C) * window;
        float halo = 0.4 * f.x * exp(-2.5 * f.z * r / H) * window;
        // Dirt Influence: dust and smudges on the lens catch the haze.
        float haze = dirtMode != 0 && extra[i].y > 0.0 ? mix(1.0, 0.25 + 1.5 * maskAt(p), extra[i].y) : 1.0;
        float3 contribution = k.rgb * (core + (0.25 * tail + halo) * haze)$LF7_GLOW_TINT$;
        // The window's last residue near H falls below the smallest normal half
        // float (2^-14); half-float readbacks keep or flush it depending on the CPU.
        // Dropping it ends the glow in exact zero on every lane.
        float3 lit = abs(contribution * light);
        if (r > 0.7 * H && max(max(lit.r, lit.g), lit.b) < 0.00006103515625) continue;
        sum += contribution;
      } else if (k.w < 2.5) {
        float c = cos(f.z);
        float s = sin(f.z);
        float u = c * q.x + s * q.y;
        float v = -s * q.x + c * q.y;$LF7_STREAK_SHAPE$
        float L = max(g.z, px);
        float T = max(g.w, 0.0);
        float au = abs(u) / L;$LF7_STREAK_ALONG$
        float glow = max(T * 3.0, 2.0 * px);$LF7_STREAK_GLOW$
        if (au >= 1.0 || abs(v) > 6.0 * glow + 3.0 * px$LF7_STREAK_REACH$) continue;
        // Exponential decay along the streak: a bright, fast-falling body near the
        // light plus a long faint tail, both faster with Taper. The end window only
        // fades the remaining tail to zero over the last quarter.
        float fast = exp(-(10.0 + 14.0 * f.x) * au);
        float slow = exp(-(2.5 + 3.5 * f.x) * au);
        float along = (0.7 * fast + 0.3 * slow) * (1.0 - smoothstep(0.75, 1.0, au));
        float w = max(T * (1.0 - f.x * au), 0.0);
        float3 across = float3(streakChannel(v, w * (1.0 - f.w)), streakChannel(v, w),
                               streakChannel(v, w * (1.0 + 2.0 * f.w)));$LF7_STREAK_ACROSS$
        float soft = 0.12 * exp(-abs(v) / glow) * along * along;
        sum += k.rgb * (across * along + soft)$LF7_STREAK_TINT$;
$EXTENDED_KINDS$      } else {
        float R = max(g.z, px);
        float4 r = ring[i];
        float4 x = extra[i];
        float limit = R * (1.0 + 0.5 * f.w + 0.12 * x.w + r.z) + 3.0 * px;
        float4 a = axis[i];
        float2 local = q;$LF7_GHOST_SPACE$
        float2 e = float2(local.x / f.y, local.y);
        if (dot(e, e) > limit * limit) continue;
        // Shading direction points back towards the Lens Center (owner reference
        // photo: a ghost past the centre keeps its sharp, coated edge on the side
        // away from the light and fades and clips on the side facing it).
        float2 dir = -normalize(float2(a.x / f.y, a.y));
        // -1 on the outer side, +1 on the side facing the Lens Center.
        float s = clamp(dot(e, dir) / R, -1.0, 1.0);
        float bodyGain = 1.0;
        if (dirtMode != 0 && x.y > 0.0) {
          // The mask in the ghost's own coordinates: scaled to the ghost and
          // offset per ghost, so every ghost shows a different patch of dust.
          float2 patch = dirtFrame.xy + fract(x.z * float2(0.7548777, 0.5698403)) * dirtFrame.zw +
                         e / R * 0.22 * min(dirtFrame.z, dirtFrame.w);
          bodyGain = mix(1.0, 0.2 + 1.6 * maskAt(patch), x.y);
        }
        // Lateral chromatic offset along the axis: red inward, blue outward.
        float2 lateral = dir * (0.3 * f.w * R);
        float4 k2 = tint2[i];
$OCCLUSION_GHOST$
        float scale = apertureScale(e, f, r, x);
        float3 value = float3(ghostChannel(e - lateral, R * (1.0 + 0.05 * f.w), dir, scale, r, a, bodyGain, k2.w$LF7_GHOST_ARGS$),
                              ghostChannel(e, R, dir, scale, r, a, bodyGain, k2.w$LF7_GHOST_ARGS$),
                              ghostChannel(e + lateral, R * (1.0 - 0.05 * f.w), dir, scale, r, a, bodyGain, k2.w$LF7_GHOST_ARGS$));
        // Side falloff dims the side facing the Lens Center; the coating colour shifts
        // across the disc.
        float side = (1.0 + k2.w) * exp(-k2.w * 1.5 * (s + 1.0));
        float3 coating = mix(k.rgb, k2.rgb, smoothstep(-1.0, 1.0, s));
        sum += coating * value * side;
        if (x.x > 0.0) {
          // Small ghosts carry a hot, whiter core inside the same rim.
          float rsoft = max((0.06 + 0.5 * a.w + 0.7 * pow(r.z, 6.0)) * R, px);
          float lens = length(e + dir * (a.z * R)) - (1.12 * R + rsoft);
          float hot = x.x * 1.6 * exp(-dot(e, e) / (0.12 * R * R)) * smoothstep(rsoft, -rsoft, lens);
          float3 middle = 0.5 * (k.rgb + k2.rgb);
          sum += hot * (0.85 * middle + 0.3 * dot(middle, kLuma));
        }
      }
    }
    sum *= light;
    if (useEnergy != 0) sum += float3(energy.eval(p).rgb);
    float diffusion = 0.0;
    if (dirtCount > 0 && dirtMode != 0) {
      // Lens Dirt: dust and droplets on the front element catch the light falling on
      // the lens (the flare's own radiance plus, by Spread, its forward scattering).
      // The light only scales the dirt's brightness; its shapes never change.
      float3 near = scatterGain.x * float3(scatterNear.eval(p).rgb);
      float3 wide = scatterGain.y * float3(scatterWide.eval(p).rgb);
      // The direction the light comes from and how much of it reaches p for the
      // Highlights: one light falls off slowly with distance (Reach); many lights (a
      // population or Bright Spots) use their scattered radiance and its gradient.
      float2 toward = lightPos - p;
      float lightDistance = length(toward);
      float2 dir = lightDistance > 1e-3 ? toward / lightDistance : float2(1, 0);
      if (glossFromScatter != 0) {
        float s = 0.5 * length(dirtFrame.zw) * 0.02;
        float2 grad = float2(
            dot(float3(scatterWide.eval(p + float2(s, 0)).rgb - scatterWide.eval(p - float2(s, 0)).rgb), kLuma),
            dot(float3(scatterWide.eval(p + float2(0, s)).rgb - scatterWide.eval(p - float2(0, s)).rgb), kLuma));
        float gl = length(grad);
        dir = gl > 1e-9 ? grad / gl : dir;
      }
      float m = maskAt(p);
      bool glossy = false;
      for (int j = 0; j < 4; ++j) {
        if (j >= dirtCount) break;
        glossy = glossy || dirtGloss[j].x > 0.0;
      }
      // Fine scratches at one mask texel, fingerprint ridges and wipe lines at three.
      float3 mark = float3(0);
      if (glossy && m > 0.0) {
        mark = maskLine(p, maskStep, m);
        float3 coarse = maskLine(p, 3.0 * maskStep, m);
        if (coarse.z > mark.z) mark = coarse;
      }
      // cos and sin of 2 (line angle - light angle).
      float2 light2 = float2(dir.x * dir.x - dir.y * dir.y, 2.0 * dir.x * dir.y);
      float c2 = mark.x * light2.x + mark.y * light2.y;
      float s2 = mark.y * light2.x - mark.x * light2.y;
      float3 dirtSum = float3(0);
      for (int j = 0; j < 4; ++j) {
        if (j >= dirtCount) break;
        float4 o = dirtOptics[j];
        float4 gl = dirtGloss[j];
        float3 lit = sum + o.x * mix(near, wide, o.x);
        float E = dot(lit, kLuma);
        float gain = 1.0$OCCLUSION_DIRT$;
        float c = dirtShape[j].y;
        float lo = 0.45 * c;
        float hi = 1.0 - 0.45 * c;
        float shape = smoothstep(lo, hi, m);
        if (E > 1e-5 && shape > 0.0) {
          float visible = 1.0 - exp(-0.8 * dirtShape[j].x * E);
          float3 hue = lit / E;
          dirtSum += dirtTint[j].rgb * shape * hue * (visible * gain);
          diffusion += o.y * shape * visible * gain;
        }
        if (gl.x > 0.0 && mark.z > 0.0) {
          // Highlights: a groove scatters light sideways, into the plane across it, so
          // a mark glints where it runs across the line to the light (across = 1) and
          // the lit marks form arcs around the light. Chromatic Spread turns each
          // colour's glint by a slightly different angle, like a grating.
          float k = exp2(1.0 + 8.0 * gl.y);
          float3 turn = 0.08 * o.z * float3(1.0, 0.0, -1.0);
          float3 cos2 = c2 * cos(turn) - s2 * sin(turn);
          float3 across = max(0.5 - 0.5 * cos2, 0.0);
          float3 lobe = pow(across, float3(k));
          float3 incident;
          if (glossFromScatter != 0) {
            incident = near + wide;
          } else {
            float R = length(dirtFrame.zw) * mix(0.02, 0.6, gl.z * gl.z);
            float q = lightDistance / R;
            // A hot zone near the light over a long tail, so glints are brightest
            // near it and still catch it across the frame.
            incident = light * (0.6 / (1.0 + q * q) + 1.5 / (1.0 + 16.0 * q * q));
          }
          float boost = 1.5 + 0.2 * sqrt(k);
          float line = min(0.5 * mark.z, 1.0);
          dirtSum += dirtTint[j].rgb * incident * lobe * (gl.x * boost * line * gain);
        }
        if (o.y > 0.0) {
          // Veiling glare near the light: the dirty lens scatters it into a soft haze.
          float3 haze = mix(near, wide, 0.25);
          dirtSum += dirtTint[j].rgb * haze * (o.y * veilGain * (0.1 + 0.9 * m) * gain);
        }
      }
      sum += dirtSum;
    }
$SPOT_RETURN$    float coverage = clamp(max(max(sum.r, sum.g), sum.b), 0, 1);
    if (useImage != 0) {
      half4 source = image.eval(p);
      if (useBlurred != 0 && diffusion > 0.0) {
        // Lit smudges diffuse the image under them and scatter part of its light away.
        float d = min(diffusion, 0.85);
        source = half4(mix(float4(source), float4(blurred.eval(p)), d) * float4(float3(1.0 - 0.25 * d), 1.0));
      }
      return half4(source.rgb + sum, source.a + coverage * (1.0 - source.a));
    }
    return half4(sum, coverage);
  }
)";

constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kOcclusionCode{{
    {"$OCCLUSION_UNIFORMS$", R"(
  uniform shader visibility;
  uniform float occlusionRadius;
  uniform float4 occlusion[48];

  float occlusionGain(float response, float V) {
    return response > 0.0 ? pow(V, response) : 1.0;
  })"},
    {"$OCCLUSION_SETUP$", R"(
    half4 seen = visibility.eval(float2(0.5));
    float V = clamp(float(seen.r), 0.0, 1.0);
    float2 shift = (float2(seen.gb) * 2.0 - 1.0) * occlusionRadius * (1.0 - V);)"},
    {"$OCCLUSION_INSTANCE$", R"(
      float occ = occlusionGain(occlusion[i].x, V);
      if (occ <= 0.0) continue;
      k.rgb *= occ;
      g.xy += shift * occlusion[i].y;)"},
    {"$OCCLUSION_GHOST$", R"(
        k2.rgb *= occ;)"},
    {"$OCCLUSION_DIRT$", " * occlusionGain(dirtShape[j].z, V)"},
}};

// Population lights (LF-4a): every instance reads its own light's visibility from
// texel `light` of a lights x 1 image (lens_flare_population_visibility) and moves by
// that light's disc radius. Lens Dirt is revealed by the already occluded radiance.
//   occlusion = (response exponent, moves with the visible centroid, light, disc radius)
constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kPopulationOcclusionCode{{
    {"$OCCLUSION_UNIFORMS$", R"(
  uniform shader visibility;
  uniform float4 occlusion[48];

  float occlusionGain(float response, float V) {
    return response > 0.0 ? pow(V, response) : 1.0;
  })"},
    {"$OCCLUSION_SETUP$", ""},
    {"$OCCLUSION_INSTANCE$", R"(
      half4 seen = visibility.eval(float2(occlusion[i].z + 0.5, 0.5));
      float V = clamp(float(seen.r), 0.0, 1.0);
      float occ = occlusionGain(occlusion[i].x, V);
      if (occ <= 0.0) continue;
      k.rgb *= occ;
      g.xy += (float2(seen.gb) * 2.0 - 1.0) * occlusion[i].w * (1.0 - V) * occlusion[i].y;)"},
    {"$OCCLUSION_GHOST$", R"(
        k2.rgb *= occ;)"},
    {"$OCCLUSION_DIRT$", ""},
}};

// Bright Spots (LF-4b): each instance reads its light's detected spot from texel
// `light` of the lights x 1 state and colour images (skia_lens_flare_spots.hpp): no spot
// skips it; the spot's offset from its cell centre moves it by its follow factor
// (ghosts by their axis position), Size by Area scales it about its centre, the spot's
// colour and gain tint it, Fast keeps only the disc and Glow of the lights past the
// eighth, and the light's visibility (when an occluder reaches the frame) dims it.
//   spot = (light, follow, disc radius, -)
constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kSpotsCode{{
    {"$OCCLUSION_UNIFORMS$", R"(
  uniform shader spotState;
  uniform shader spotColor;
  uniform shader visibility;
  uniform int useVisibility;
  uniform int radianceOnly;
  uniform float4 occlusion[48];
  uniform float4 spot[48];

  float occlusionGain(float response, float V) {
    return response > 0.0 ? pow(V, response) : 1.0;
  })"},
    {"$OCCLUSION_SETUP$", ""},
    {"$OCCLUSION_INSTANCE$", R"(
      float2 spotAt = float2(spot[i].x + 0.5, 0.5);
      half4 st = spotState.eval(spotAt);
      if (float(st.a) <= 0.0) continue;
      half4 sc = spotColor.eval(spotAt);
      if (float(sc.a) < 0.5 && k.w > 1.5) continue;
      float spotScale = max(float(st.b), 0.05);
      float3 lit = float3(sc.rgb) * float(st.a);
      g.xy += float2(st.rg) * spot[i].y;
      if (useVisibility != 0) {
        half4 seen = visibility.eval(spotAt);
        float V = clamp(float(seen.r), 0.0, 1.0);
        float occ = occlusionGain(occlusion[i].x, V);
        if (occ <= 0.0) continue;
        lit *= occ;
        g.xy += (float2(seen.gb) * 2.0 - 1.0) * spot[i].z * spotScale * (1.0 - V) * occlusion[i].y;
      }
      k.rgb *= lit;)"},
    {"$SPOT_SCALE$", R"(
      q /= spotScale;)"},
    {"$SPOT_RETURN$", R"(    if (radianceOnly != 0) return half4(half3(sum), 0.0);
)"},
    {"$OCCLUSION_GHOST$", R"(
        k2.rgb *= lit;)"},
    {"$OCCLUSION_DIRT$", ""},
}};

// The plain and occluded variants each come with and without the LF-2a kinds
// (lens_flare_kinds_shader.hpp); a flare drawing only the LF-1 kinds compiles the
// original source, so its pixels never change. The featured variant (LF-7,
// lens_flare_features_shader.hpp) adds the element improvements to the extended one;
// only a batch holding an instance with an LF-7 value uses it.
// Plain: nothing occludes; occluded: the single light's visibility; population: each
// instance's own light's visibility (LF-4a).
// Spots: each instance's detected Bright Spot (LF-4b).
enum class Occlusion { plain, single, population, spots };

enum class Variant { classic, extended, featured };

std::string flare_source(Occlusion occlusion, Variant variant) {
  std::string source(kLensFlare);
  const auto replace = [&](std::string_view marker, std::string_view code) {
    const auto at = source.find(marker);
    source.replace(at, marker.size(), code);
  };
  const bool extended = variant != Variant::classic;
  const bool featured = variant == Variant::featured;
  if (occlusion == Occlusion::spots) {
    for (const auto& [marker, code] : kSpotsCode) replace(marker, code);
  } else {
    const auto& codes = occlusion == Occlusion::population ? kPopulationOcclusionCode : kOcclusionCode;
    for (const auto& [marker, code] : codes) replace(marker, occlusion != Occlusion::plain ? code : std::string_view{});
    replace("$SPOT_SCALE$", {});
    replace("$SPOT_RETURN$", {});
  }
  if (featured) {
    replace("$EXTENDED_FUNCTIONS$", std::string(lens_flare_kind_functions()) +
                                         std::string(lens_flare_feature_functions()));
  } else {
    replace("$EXTENDED_FUNCTIONS$", extended ? lens_flare_kind_functions() : std::string_view{});
  }
  replace("$EXTENDED_KINDS$", featured ? lens_flare_feature_branch()
                              : extended ? lens_flare_kind_branch() : std::string_view{});
  // The LF-7 markers (some appear more than once): their code, or nothing.
  for (const auto& [marker, code] : lens_flare_feature_code())
    for (auto at = source.find(marker); at != std::string::npos; at = source.find(marker, at))
      source.replace(at, marker.size(), featured ? code : std::string_view{});
  return source;
}

const SkRuntimeEffect& flare_effect(Occlusion occlusion, Variant variant) {
  static const auto make = [](Occlusion mode, Variant kinds) {
    auto result = SkRuntimeEffect::MakeForShader(SkString(flare_source(mode, kinds).c_str()));
    if (!result.effect) throw std::runtime_error("Lens Flare shader unavailable: " + std::string(result.errorText.c_str()));
    return result.effect;
  };
  if (variant == Variant::featured) {
    // LF-7: compiled on first use only.
    switch (occlusion) {
      case Occlusion::spots: {
        static const auto spots = make(Occlusion::spots, Variant::featured);
        return *spots;
      }
      case Occlusion::population: {
        static const auto population = make(Occlusion::population, Variant::featured);
        return *population;
      }
      case Occlusion::single: {
        static const auto occluding = make(Occlusion::single, Variant::featured);
        return *occluding;
      }
      case Occlusion::plain:
        break;
    }
    static const auto plain = make(Occlusion::plain, Variant::featured);
    return *plain;
  }
  const bool extended = variant == Variant::extended;
  if (occlusion == Occlusion::spots) {
    if (!extended) {
      static const auto spots = make(Occlusion::spots, Variant::classic);
      return *spots;
    }
    static const auto spots = make(Occlusion::spots, Variant::extended);
    return *spots;
  }
  if (occlusion == Occlusion::population) {
    if (!extended) {
      static const auto population = make(Occlusion::population, Variant::classic);
      return *population;
    }
    static const auto population = make(Occlusion::population, Variant::extended);
    return *population;
  }
  const bool occluded = occlusion == Occlusion::single;
  if (!extended) {
    static const auto plain = make(Occlusion::plain, Variant::classic);
    static const auto occluding = make(Occlusion::single, Variant::classic);
    return occluded ? *occluding : *plain;
  }
  static const auto plain = make(Occlusion::plain, Variant::extended);
  static const auto occluding = make(Occlusion::single, Variant::extended);
  return occluded ? *occluding : *plain;
}

sk_sp<SkBlender> additive_blender() {
  static const auto runtime = SkRuntimeEffect::MakeForBlender(SkString(R"(
    half4 main(half4 source, half4 destination) {
      return half4(source.rgb + destination.rgb, min(source.a + destination.a, 1));
    }
  )")).effect;
  if (!runtime) throw std::runtime_error("Lens Flare compositor unavailable");
  return SkRuntimeEffectBuilder(runtime).makeBlender();
}

SkMatrix sk_matrix(core::AffineTransform m) {
  return SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx), float(m.b), float(m.d), float(m.ty), 0, 0, 1);
}

} // namespace

bool lens_flare_replaces_input(const core::EvaluatedEffect& effect) noexcept {
  return effect.type == core::EffectType::lens_flare && effect.lens_flare.show == core::LensFlareShow::flare_only;
}

bool draw_lens_flare_stage(SkSurface& surface, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& stack_dirt, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  auto* canvas = surface.getCanvas();
  const bool flare_only = lens_flare_replaces_input(effect);
  const bool with_image = !flare_only && effect.blend_mode == core::BlendMode::normal && input;
  if (with_image) canvas->drawImage(input, 0, 0);
  const auto* flare = effect.lens_flare_render.data.get();
  if (!flare || flare->instances.empty()) return true;

  // Artboard units -> stage pixels.
  SkMatrix to_pixels = SkMatrix::Scale(float(scale), float(scale));
  to_pixels.preTranslate(float(-bounds.x), float(-bounds.y));
  to_pixels.preConcat(sk_matrix(flare->artboard_to_owner));
  SkMatrix to_artboard;
  if (!to_pixels.invert(&to_artboard)) return true;
  const double units_per_pixel = 1. / std::max(1e-9, std::sqrt(std::abs(double(to_pixels.getScaleX()) * to_pixels.getScaleY() -
      double(to_pixels.getSkewX()) * to_pixels.getSkewY())));

  // Population lights (LF-4a) carry their own colours: the pass's light is white.
  const bool population = !flare->lights.empty();
  const auto light_color = population ? SkColor4f{1, 1, 1, 1} : working_color(effect.lens_flare.light_color);
  // Bright Spots (LF-4b): the lights are found in the input on the GPU first.
  LensFlareSpotShaders spots;
  if (flare->spots) {
    if (!population || !input) return true;
    if (!detect_lens_flare_spots(surface, effect, *flare, to_pixels, input, spots, metrics)) {
      ++metrics.effect_surface_failures;
      return true;
    }
  }
  // Occluders: the light's visibility measured on the GPU; null keeps the plain pass.
  const auto visibility = flare->spots ? spots.visibility
      : population ? lens_flare_population_visibility(surface, effect, *flare, metrics)
                   : lens_flare_visibility(surface, effect, *flare, metrics);
  const bool occluded = bool(visibility);
  const auto occlusion = flare->spots ? Occlusion::spots
      : !occluded ? Occlusion::plain : population ? Occlusion::population : Occlusion::single;
  PopulationPack pack;
  if (population) {
    for (const auto& light : flare->lights) {
      pack.colors.push_back(flare->spots ? SkColor4f{1, 1, 1, 1} : working_color(light.color));
      pack.radii.push_back(float(light.occlusion.radius));
    }
  }
  if (flare->spots) {
    pack.spots = true;
    pack.reach = core::lens_flare_spot_reach(flare->spots->grid, effect.lens_flare.spot_stability);
    pack.scale = core::lens_flare_spot_max_scale(effect.lens_flare.spot_size_by_area);
  }
  const auto batches = pack_batches(flare->instances, units_per_pixel, flare->frame,
                                    !occluded ? 0. : population ? 1. : flare->occlusion.radius, population ? &pack : nullptr);
  // Lens Dirt elements (at most four reach the shader) and the shared mask.
  std::array<SkV4, 4> dirt_tint{}, dirt_shape{}, dirt_optics{}, dirt_gloss{};
  int dirt_count = 0;
  bool scattering = false;
  bool glossy = false;
  for (const auto& instance : flare->instances) {
    if (instance.kind != core::LensFlareInstanceKind::dirt || dirt_count == 4) continue;
    const auto color = working_color(instance.color);
    const float energy = float(instance.energy) * color.fA;
    dirt_tint[std::size_t(dirt_count)] = {color.fR * energy, color.fG * energy, color.fB * energy, 0};
    dirt_gloss[std::size_t(dirt_count)] = {float(instance.highlights), float(instance.sharpness),
                                             float(instance.reach), 0};
    glossy = glossy || instance.highlights > 0;
    dirt_optics[std::size_t(dirt_count)] = {float(instance.spread), float(instance.veil), float(instance.chroma), 0};
    scattering = scattering || instance.spread > 0 || instance.veil > 0;
    dirt_shape[std::size_t(dirt_count++)] = {float(instance.reveal), float(instance.contrast),
                                             occluded ? float(instance.occlusion_response) : 0.f, 0};
  }
  const auto mask = [&]() -> LensFlareDirtShader {
    // An earlier stage of this stack: its pixels already lie exactly over this stage's.
    if (stack_dirt) {
      const SkSamplingOptions linear(SkFilterMode::kLinear);
      return {stack_dirt->makeShader(SkTileMode::kMirror, SkTileMode::kMirror, linear, &to_artboard), true, units_per_pixel};
    }
    if (!effect.lens_flare_dirt_scene)
      return lens_flare_dirt_shader(*canvas, flare->dirt, flare->frame, 1. / units_per_pixel, metrics);
    const auto rect = effect.lens_flare_dirt_rect;
    return lens_flare_image_dirt_shader(
        surface_source_image(surface, effect.lens_flare_dirt_scene, {rect.x + rect.width * .5, rect.y + rect.height * .5},
                             {rect.width, rect.height}, quality, metrics),
        flare->frame);
  }();
  const int dirt_mode = mask.shader ? (mask.luminance ? 2 : 1) : 0;
  if (!dirt_mode) dirt_count = 0;
  // Many lights find the Highlights' direction in their scattered radiance.
  const bool many_lights = population || bool(flare->spots);
  scattering = (scattering || (glossy && many_lights)) && dirt_count > 0;
  glossy = glossy && dirt_count > 0;
  const bool veiled = dirt_count > 0 && with_image &&
      std::ranges::any_of(dirt_optics, [](const SkV4& optics) { return optics.y > 0; });
  // Textured elements (LF-5): drawn additively after the procedural passes, meeting
  // the light like the batches do (its visibility, population light or spot).
  const bool textured = std::ranges::any_of(flare->instances, [](const core::LensFlareInstance& instance) {
    return instance.kind == core::LensFlareInstanceKind::texture || instance.kind == core::LensFlareInstanceKind::moon;
  });
  const bool image_ghosts = std::ranges::any_of(flare->instances, [](const core::LensFlareInstance& instance) {
    return instance.kind == core::LensFlareInstanceKind::image_ghost;
  });
  if (batches.empty() && dirt_count == 0 && !textured && !image_ghosts) return true;
  const auto draw_textures = [&] {
    if (!textured && !image_ghosts) return;
    LensFlareTexturePass pass;
    using Mode = LensFlareTexturePass::Mode;
    pass.mode = flare->spots ? Mode::spots : !occluded ? Mode::plain : population ? Mode::population : Mode::single;
    pass.visibility = visibility;
    pass.use_visibility = occluded;
    pass.spot_state = spots.state;
    pass.spot_color = spots.color;
    pass.light = light_color;
    pass.light_colors = pack.colors;
    pass.spot_reach = pack.reach;
    pass.spot_scale = pack.scale;
    pass.blender = additive_blender();
    if (textured) draw_lens_flare_textures(*canvas, *flare, pass, metrics);
    if (image_ghosts) {
      LensFlareImageGhostPass ghosts;
      ghosts.input = input;
      ghosts.to_pixels = to_pixels;
      ghosts.dirt = mask.shader;
      ghosts.dirt_mode = dirt_mode;
      ghosts.quality = quality;
      ghosts.lights = pass;
      draw_lens_flare_image_ghosts(surface, *canvas, effect, *flare, ghosts, metrics);
    }
  };

  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  // Fog on Chroma Fans: the shared scalar noise, warped into wisps. One pattern for the
  // whole flare, because it is the air they all light; each fan reads it at its own size.
  const auto fog_noise = [&]() -> sk_sp<SkShader> {
    const bool foggy = std::ranges::any_of(flare->instances, [](const core::LensFlareInstance& instance) {
      return instance.kind == core::LensFlareInstanceKind::fan && instance.fog > 0;
    });
    if (!foggy) return transparent;
    core::ScalarNoiseSettings settings;
    settings.frequency = 1;
    settings.octaves = 5;
    settings.roughness = .55;
    settings.w = flare->fog_phase;
    // The wisps: a Perlin noise moves the fog's Offset per pixel by up to 0.45 cells.
    core::ScalarNoiseSettings wisps;
    wisps.family = core::ScalarNoiseFamily::perlin;
    wisps.frequency = 1;
    wisps.seed = 17;
    auto wisp_noise = scalar_noise_shader(wisps, {}, quality, {.001, 0}, {0, .001});
    if (!wisp_noise) return transparent;
    static const auto shift_effect = [] {
      auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
        uniform shader wisps; uniform float2 at;
        half4 main(float2 p) { return half4(-0.45 * (float(wisps.eval(p + at).r) * 2 - 1), 0, 0, 1); }
      )"));
      if (!compiled.effect) std::fprintf(stderr, "Lens Flare fog wisps: %s\n", compiled.errorText.c_str());
      return std::move(compiled.effect);
    }();
    if (!shift_effect) return transparent;
    const auto shift = [&](SkV2 at) {
      SkRuntimeShaderBuilder builder(shift_effect);
      builder.child("wisps") = wisp_noise;
      builder.uniform("at") = at;
      return builder.makeShader();
    };
    NoiseShaderControls controls;
    controls.offset_x = shift({0, 0});
    controls.offset_y = shift({19.19f, 73.73f});
    auto noise = scalar_noise_shader(settings, {}, quality, {.001, 0}, {0, .001}, nullptr, &controls);
    return noise ? noise : transparent;
  }();
  bool radiance_only = false;
  double pass_px = units_per_pixel;
  sk_sp<SkShader> scatter_near, scatter_wide, blurred;
  SkV2 scatter_gain{0, 0};
  const auto image = with_image ? input->makeShader(SkSamplingOptions(SkFilterMode::kNearest), &to_artboard) : transparent;
  const auto draw = [&](const Batch* batch, bool first, bool last, const sk_sp<SkShader>& energy, core::Rect area,
                        SkCanvas& target) {
    const auto variant = !batch ? Variant::classic
        : batch->featured ? Variant::featured : batch->extended ? Variant::extended : Variant::classic;
    SkRuntimeShaderBuilder builder(sk_ref_sp(&flare_effect(occlusion, variant)));
    builder.child("image") = first && with_image && &target == canvas ? image : transparent;
    builder.child("dirt") = dirt_mode ? mask.shader : transparent;
    builder.child("energy") = energy ? energy : transparent;
    builder.child("scatterNear") = last && scatter_near ? scatter_near : transparent;
    builder.child("scatterWide") = last && scatter_wide ? scatter_wide : transparent;
    builder.child("blurred") = blurred ? blurred : transparent;
    builder.child("fog") = variant == Variant::featured ? fog_noise : transparent;
    builder.uniform("useImage") = first && with_image && &target == canvas ? 1 : 0;
    builder.uniform("useBlurred") = first && last && blurred && &target == canvas ? 1 : 0;
    builder.uniform("useEnergy") = energy ? 1 : 0;
    builder.uniform("dirtMode") = dirt_mode;
    builder.uniform("count") = batch ? batch->count : 0;
    builder.uniform("dirtCount") = last ? dirt_count : 0;
    builder.uniform("px") = float(pass_px);
    builder.uniform("light") = SkV3{light_color.fR, light_color.fG, light_color.fB};
    builder.uniform("dirtFrame") = SkV4{float(flare->frame.x), float(flare->frame.y), float(flare->frame.width),
                                        float(flare->frame.height)};
    builder.uniform("dirtTint").set(dirt_tint.data(), 4);
    builder.uniform("dirtShape").set(dirt_shape.data(), 4);
    builder.uniform("dirtOptics").set(dirt_optics.data(), 4);
    builder.uniform("dirtGloss").set(dirt_gloss.data(), 4);
    builder.uniform("lightPos") = SkV2{float(flare->light.x), float(flare->light.y)};
    builder.uniform("maskStep") = float(std::max(mask.texel, pass_px));
    builder.uniform("glossFromScatter") = many_lights && last && scatter_wide ? 1 : 0;
    builder.uniform("scatterGain") = last && scatter_near ? scatter_gain : SkV2{0, 0};
    builder.uniform("veilGain") = .5f;
    static const Batch empty;
    const auto& values = batch ? *batch : empty;
    builder.uniform("geo").set(values.geo.data(), kLensFlareBatch);
    builder.uniform("form").set(values.form.data(), kLensFlareBatch);
    builder.uniform("ring").set(values.ring.data(), kLensFlareBatch);
    builder.uniform("tint").set(values.tint.data(), kLensFlareBatch);
    builder.uniform("axis").set(values.axis.data(), kLensFlareBatch);
    builder.uniform("tint2").set(values.tint2.data(), kLensFlareBatch);
    builder.uniform("extra").set(values.extra.data(), kLensFlareBatch);
    if (variant == Variant::featured) {
      builder.uniform("rayA").set(values.features.ray_a.data(), kLensFlareBatch);
      builder.uniform("rayB").set(values.features.ray_b.data(), kLensFlareBatch);
      builder.uniform("rampA").set(values.features.ramp_a.data(), kLensFlareBatch);
      builder.uniform("rampB").set(values.features.ramp_b.data(), kLensFlareBatch);
      builder.uniform("rampC").set(values.features.ramp_c.data(), kLensFlareBatch);
    }
    if (occlusion == Occlusion::spots) {
      builder.child("spotState") = spots.state;
      builder.child("spotColor") = spots.color;
      builder.child("visibility") = occluded ? visibility : transparent;
      builder.uniform("useVisibility") = occluded ? 1 : 0;
      builder.uniform("radianceOnly") = radiance_only ? 1 : 0;
      builder.uniform("occlusion").set(values.occlusion.data(), kLensFlareBatch);
      builder.uniform("spot").set(values.spot.data(), kLensFlareBatch);
    } else if (occluded) {
      builder.child("visibility") = visibility;
      if (!population) builder.uniform("occlusionRadius") = float(flare->occlusion.radius);
      builder.uniform("occlusion").set(values.occlusion.data(), kLensFlareBatch);
    }
    SkPaint paint;
    paint.setShader(builder.makeShader());
    if (first) paint.setBlendMode(SkBlendMode::kSrc);
    else if (radiance_only) paint.setBlendMode(SkBlendMode::kSrcOver);
    else paint.setBlender(additive_blender());
    target.drawRect(lens_flare_sk_rect(area), paint);
    ++metrics.draw_calls;
  };

  core::Rect all;
  for (const auto& batch : batches) all = lens_flare_unite(all, batch.area);
  if (dirt_count > 0) all = lens_flare_intersect(all.empty() ? flare->frame : all, flare->frame);
  // Scattered light and the Highlights reach the dirt everywhere on the lens.
  if (scattering || glossy) all = flare->frame;
  if (scattering) {
    // Lens Dirt's forward scattering: the flare's radiance at low resolution over the
    // frame grown by half its size on each side (a light just outside the frame still
    // lights the dirt), blurred near (5 % of the frame diagonal) and wide (20 %). Each
    // blur is peak-normalised by (sigma / 10 % of the diagonal)^2, so the scattered light
    // does not depend on the resolution or the frame size. Without a surface the dirt
    // falls back to the flare's own radiance.
    const auto& frame = flare->frame;
    const core::Rect reach{frame.x - frame.width * .5, frame.y - frame.height * .5, frame.width * 2,
                           frame.height * 2};
    const double unit = std::max(reach.width, reach.height) / 1024.;
    const int width = std::max(1, int(std::ceil(reach.width / unit)));
    const int height = std::max(1, int(std::ceil(reach.height / unit)));
    auto low = surface.makeSurface(working_surface_info(width, height));
    if (!low) ++metrics.effect_surface_failures;
    if (low) {
      auto* target = low->getCanvas();
      target->clear(SK_ColorTRANSPARENT);
      target->scale(float(1. / unit), float(1. / unit));
      target->translate(float(-reach.x), float(-reach.y));
      const bool spots_pass = occlusion == Occlusion::spots;
      radiance_only = spots_pass;
      pass_px = unit;
      for (const auto& batch : batches) {
        const auto area = lens_flare_intersect(batch.reach, reach);
        if (!area.empty()) draw(&batch, batch.first && !spots_pass, false, nullptr, area, *target);
      }
      radiance_only = false;
      pass_px = units_per_pixel;
      const auto radiance = low->makeImageSnapshot();
      const double diagonal = std::hypot(frame.width, frame.height);
      const double near_sigma = .05 * diagonal;
      const double wide_sigma = .2 * diagonal;
      const double reference = .1 * diagonal;
      const auto near = lens_flare_blurred(surface, radiance, float(near_sigma / unit), 1, metrics);
      const auto wide = lens_flare_blurred(surface, radiance, float(wide_sigma / unit), 1, metrics);
      if (near && wide) {
        SkMatrix local = SkMatrix::Translate(float(reach.x), float(reach.y));
        local.preScale(float(unit), float(unit));
        const SkSamplingOptions linear(SkFilterMode::kLinear);
        scatter_near = near->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear, &local);
        scatter_wide = wide->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear, &local);
        scatter_gain = {float((near_sigma / reference) * (near_sigma / reference)),
                        float((wide_sigma / reference) * (wide_sigma / reference))};
      }
    }
  }
  if (veiled) {
    // Smudge diffusion: the input softened by about 0.6 % of the frame diagonal.
    const double diagonal = std::hypot(double(input->width()), double(input->height()));
    const auto soft = lens_flare_blurred(surface, input, float(.006 * diagonal), 2, metrics);
    if (soft) {
      SkMatrix local = to_artboard;
      local.preScale(2.f, 2.f);
      blurred = soft->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear), &local);
    }
  }
  canvas->save();
  canvas->concat(to_pixels);
  // Bright Spots always sum their radiance first (hardware Src Over with zero alpha adds
  // without reading the target in the shader), then one pass composites it.
  const bool summed_spots = occlusion == Occlusion::spots;
  if (!summed_spots && (batches.size() <= 1 || dirt_count == 0)) {
    // One pass per batch; Lens Dirt reads the single batch's radiance.
    for (std::size_t i = 0; i < batches.size(); ++i) {
      const bool last = i + 1 == batches.size();
      const auto area = last && dirt_count > 0 ? all : batches[i].area;
      if (area.empty()) continue;
      draw(&batches[i], batches[i].first, last, nullptr, area, *canvas);
    }
    draw_textures();
    canvas->restore();
    return true;
  }
  // Lens Dirt over several batches: their summed radiance first, then one pass that
  // adds it, reveals the dirt by it and composites the input.
  auto radiance = surface.makeSurface(working_surface_info(surface.width(), surface.height()));
  if (!radiance) {
    canvas->restore();
    ++metrics.effect_surface_failures;
    return false;
  }
  auto* scratch = radiance->getCanvas();
  scratch->clear(SK_ColorTRANSPARENT);
  scratch->concat(to_pixels);
  radiance_only = summed_spots;
  for (std::size_t i = 0; i < batches.size(); ++i)
    if (!batches[i].area.empty())
      draw(&batches[i], batches[i].first && !summed_spots, false, nullptr, batches[i].area, *scratch);
  radiance_only = false;
  const auto summed = radiance->makeImageSnapshot()->makeShader(SkSamplingOptions(SkFilterMode::kNearest), &to_artboard);
  draw(nullptr, true, true, summed, all, *canvas);
  draw_textures();
  canvas->restore();
  return true;
}
} // namespace vecto::renderer::detail
