#include "skia_paint_mix_programs.hpp"
#include "skia_f16_sksl.hpp"
#include "skia_pigment_sksl.hpp"
#include <cstdio>
#include <string>

namespace vecto::renderer::paint_mix {
namespace {

// paint_pigment::Mixer::mix: alpha weights paint, luminance its tint strength,
// identical straight colors keep their exact hue.
constexpr char kMix[] = R"(
  float4 pigmentMix(float4 a, float4 b, float amount) {
    if (amount <= 0 || a == b) return a;
    if (amount >= 1) return b;
    float ma = (1 - amount) * a.a, mb = amount * b.a, alpha = ma + mb;
    if (a.a <= 0 || b.a <= 0) return a * (1 - amount) + b * amount;
    float3 ca = clamp(a.rgb / a.a, 0, 1), cb = clamp(b.rgb / b.a, 0, 1);
    if (ca == cb) return float4(ca * alpha, alpha);
    float4 la, ha, lb, hb;
    pigmentBases(ca, la, ha); pigmentBases(cb, lb, hb);
    float lumA = 0, lumB = 0;
    for (int i = 0; i < 38; ++i) {
      float4 basesA = pigmentBasesA[i], basesB = pigmentBasesB[i];
      lumA += pigmentRgbY[i].w * max(dot(la, basesA) + dot(ha, basesB), minimumReflectance);
      lumB += pigmentRgbY[i].w * max(dot(lb, basesA) + dot(hb, basesB), minimumReflectance);
    }
    float t = mb * lumB / (ma * lumA + mb * lumB);
    float3 rgb = float3(0);
    for (int i = 0; i < 38; ++i) {
      float4 basesA = pigmentBasesA[i], basesB = pigmentBasesB[i];
      float ra = max(dot(la, basesA) + dot(ha, basesB), minimumReflectance);
      float rb = max(dot(lb, basesA) + dot(hb, basesB), minimumReflectance);
      float k = (1 - ra) * (1 - ra) / (2 * ra) * (1 - t) + (1 - rb) * (1 - rb) / (2 * rb) * t;
      rgb += pigmentRgbY[i].xyz / (1 + k + sqrt(k * (k + 2)));
    }
    return float4(clamp(rgb, 0, 1) * alpha, alpha);
  }
)";

// paint_composite: the layer seen at its opacity and blend mode, and solved back.
constexpr char kLayer[] = R"(
  uniform float layerOpacity; uniform int layerKind; uniform int blendCode; uniform int perceptual;
  float burnOf(float d, float s) { return abs(d - 1) <= 1e-5 ? 1 : abs(s) <= 1e-5 ? 0 : 1 - min(1, (1 - d) / s); }
  float dodgeOf(float d, float s) { return abs(d) <= 1e-5 ? 0 : abs(s - 1) <= 1e-5 ? 1 : min(1, d / (1 - s)); }
  float hardOf(float control, float other) {
    float t = 2 * control;
    return control <= .5 ? other * t : other + (t - 1) - other * (t - 1);
  }
  float blendRaw(float s, float d) {
    int m = blendCode;
    if (m == 1) return sqrt(max(0, s * d));
    if (m == 2) return min(s, d);
    if (m == 3) return s * d;
    if (m == 4) return d >= 1 ? 1 : s <= 0 ? 0 : 1 - min(1, (1 - d) / s);
    if (m == 5) return max(0, s + d - 1);
    if (m == 6) return max(s, d);
    if (m == 7) return s + d - s * d;
    if (m == 8) return d <= 0 ? 0 : s >= 1 ? 1 : min(1, d / (1 - s));
    if (m == 9) return hardOf(d, s);
    if (m == 10) {
      if (s <= .5) return d - (1 - 2 * s) * d * (1 - d);
      float lifted = d <= .25 ? ((16 * d - 12) * d + 4) * d : sqrt(d);
      return d + (2 * s - 1) * (lifted - d);
    }
    if (m == 11) return hardOf(s, d);
    if (m == 12) return s < .5 ? burnOf(d, 2 * s) : dodgeOf(d, 2 * (s - .5));
    if (m == 13) return clamp(d + 2 * s - 1, 0, 1);
    if (m == 14) return s < .5 ? min(d, 2 * s) : max(d, 2 * s - 1);
    if (m == 15) return s + d >= .99999 ? 1 : 0;
    if (m == 16) return abs(s - d);
    if (m == 17) return s + d - 2 * s * d;
    if (m == 18) return max(0, d - s);
    if (m == 19) return s <= 1e-5 ? 1 : min(1, d / s);
    if (m == 20) return .5 * (s + d);
    if (m == 21) return 1 - abs(1 - s - d);
    if (m == 22) return s >= .99999 ? 1 : min(1, d * d / (1 - s));
    if (m == 23) return d >= .99999 ? 1 : min(1, s * s / (1 - d));
    if (m == 24) return clamp(.5 - 2 * (s - .5) * (d - .5), 0, 1);
    return s;
  }
  float encodeSrgb(float v) { return v <= .0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - .055; }
  float decodeSrgb(float v) { return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4); }
  float blendOf(float s, float d) {
    return perceptual != 0 ? decodeSrgb(blendRaw(encodeSrgb(s), encodeSrgb(d))) : blendRaw(s, d);
  }
  float channelOf(float sc, float sa, float dc, float da) {
    float s = sa > 0 ? sc / sa : 0, d = da > 0 ? dc / da : 0;
    return sc * (1 - da) + dc * (1 - sa) + sa * da * blendOf(s, d);
  }
  float4 visible(float4 pixel, float4 below) {
    float4 s = pixel * layerOpacity;
    if (layerKind == 0) return s + below * (1 - s.a);
    if (layerKind == 1) return min(float4(1), s + below);
    return float4(channelOf(s.r, s.a, below.r, below.a), channelOf(s.g, s.a, below.g, below.a),
                  channelOf(s.b, s.a, below.b, below.a), s.a + below.a - s.a * below.a);
  }
  float missOf(float s, float target, float sa, float dc, float da) { return channelOf(s * sa, sa, dc, da) - target; }
  float solveChannel(float target, float start, float sa, float dc, float da, out float miss) {
    float d = da > 0 ? dc / da : 0;
    float kink = blendCode == 16 ? d : blendCode == 21
        ? (perceptual != 0 ? decodeSrgb(1 - encodeSrgb(d)) : 1 - d) : -1;
    float best = start;
    miss = abs(missOf(start, target, sa, dc, da));
    if (miss <= 1e-6) return best;
    for (int e = 0; e < 2; ++e) {
      float end = float(e);
      float lo = start;
      float hi = kink > min(start, end) && kink < max(start, end) ? kink : end;
      float atLo = missOf(lo, target, sa, dc, da), atHi = missOf(hi, target, sa, dc, da);
      float s = abs(atHi) < abs(atLo) ? hi : lo;
      if ((atLo < 0) != (atHi < 0)) {
        for (int i = 0; i < 16; ++i) {
          float mid = .5 * (lo + hi);
          if ((missOf(mid, target, sa, dc, da) < 0) == (atLo < 0)) lo = mid; else hi = mid;
        }
        s = .5 * (lo + hi);
      }
      float m = abs(missOf(s, target, sa, dc, da));
      if (m < miss - 1e-7) { best = s; miss = m; }
    }
    return best;
  }
  const float kOpaque = 1 - 1.0 / 1024;
  float4 solveNormal(float4 target, float sa, float opacity, float4 below) {
    if (below.a < kOpaque) {
      sa = (target.a - below.a) / (1 - below.a);
    } else {
      for (int c = 0; c < 3; ++c) {
        if (below[c] > 0) sa = max(sa, 1 - target[c] / below[c]);
        if (below[c] < 1) sa = max(sa, (target[c] - below[c]) / (1 - below[c]));
      }
    }
    sa = clamp(sa, 0, opacity);
    return float4(clamp(target.rgb - below.rgb * (1 - sa), float3(0), float3(sa)), sa);
  }
  float4 solveAdd(float4 target, float sa, float opacity, float4 below) {
    if (below.a < kOpaque && target.a < 1) sa = target.a - below.a;
    else for (int c = 0; c < 3; ++c) sa = max(sa, target[c] - below[c]);
    sa = clamp(sa, 0, opacity);
    return float4(clamp(target.rgb - below.rgb, float3(0), float3(sa)), sa);
  }
  float4 solveSeparable(float4 target, float4 pixel, float sa, float opacity, float4 below) {
    bool opaque = below.a >= kOpaque;
    sa = clamp(opaque ? sa : (target.a - below.a) / (1 - below.a), 0, opacity);
    float4 result = float4(0);
    for (int attempt = 0; attempt < 2; ++attempt) {
      float worst = 0;
      for (int c = 0; c < 3; ++c) {
        float start = pixel.a > 0 ? clamp(pixel[c] / pixel.a, 0, 1) : below.a > 0 ? clamp(below[c] / below.a, 0, 1) : 0;
        float miss;
        result[c] = sa * solveChannel(target[c], start, sa, below[c], below.a, miss);
        worst = max(worst, miss);
      }
      result.a = sa;
      // Over an opaque backdrop a layer too faint to reach the target is given
      // its full opacity rather than leave the effect undone.
      if (attempt > 0 || !(worst > 1.0 / 1024 && opaque && sa < opacity)) break;
      sa = opacity;
    }
    return result;
  }
  float4 solveLayer(float4 target, float4 pixel, float4 below) {
    float opacity = layerOpacity;
    if (opacity <= 1e-6) return pixel;
    float sa = pixel.a * opacity;
    float4 s = layerKind == 0 ? solveNormal(target, sa, opacity, below)
        : layerKind == 1 ? solveAdd(target, sa, opacity, below) : solveSeparable(target, pixel, sa, opacity, below);
    float a = min(1, s.a / opacity);
    return float4(clamp(s.rgb / opacity, float3(0), float3(a)), a);
  }
)";

constexpr char kSeen[] = R"(
  uniform shader canvas; uniform shader under;
  float4 main(float2 p) { return nearest(visible(canvas.eval(p), under.eval(p))); }
)";

// Pickup window pixel q of window pixel p; inside its rect the brush carries paint.
constexpr char kCarried[] = R"(
  uniform float2 pickupOffset; uniform float2 pickupSize; uniform float pickedUp;
  bool carries(float2 q) { return pickedUp > 0 && q.x >= 0 && q.y >= 0 && q.x < pickupSize.x && q.y < pickupSize.y; }
)";

constexpr char kHeld[] = R"(
  uniform shader seen; uniform shader pickup;
  float4 main(float2 p) {
    float2 q = p + pickupOffset;
    return carries(q) ? pickup.eval(q) : seen.eval(p);
  }
)";

constexpr char kPickup[] = R"(
  uniform shader seen; uniform shader held; uniform float pickupAmount;
  float4 main(float2 p) {
    float4 canvasPixel = seen.eval(p);
    return carries(p + pickupOffset) ? nearest(pigmentMix(held.eval(p), canvasPixel, pickupAmount)) : canvasPixel;
  }
)";

// The deposit: fresh ink mixed into the carried paint, laid down by coverage
// times strength per travelled distance, onto what the brush sees.
constexpr char kPaint[] = R"(
  uniform shader canvas; uniform shader seen; uniform shader under; uniform shader coverage; uniform shader held;
  uniform shader grid; uniform shader mean; uniform shader carried;
  uniform float4 fresh; uniform float freshAmount; uniform float softening; uniform float strength; uniform float travel;
  uniform float continuing; uniform float dull; uniform float blurring; uniform float backdrop;
  uniform float2 origin; uniform float factor; uniform float2 gridCell; uniform float2 gridHalo; uniform float2 fieldSize;
  float logOneMinus(float c) { return c < 1e-4 ? -c - c * c * .5 : log(1 - c); }
  float oneMinusExp(float x) { return x > -1e-4 ? -x - x * x * .5 : 1 - exp(x); }
  // PaintBlurField::at: bilinear between the coarse grid's cells.
  float4 blurred(float2 p) {
    float2 layer = origin + p;
    if (factor <= 1) return grid.eval(layer - gridCell + gridHalo);
    float2 u = layer / factor - .5 - gridCell;
    float2 i = clamp(floor(u), float2(0), fieldSize - 2);
    float2 f = clamp(u - i, 0, 1);
    float2 c = i + gridHalo + .5;
    float4 a = grid.eval(c), b = grid.eval(c + float2(1, 0)), d = grid.eval(c + float2(0, 1)), e = grid.eval(c + 1);
    float4 top = a + (b - a) * f.x, bottom = d + (e - d) * f.x;
    return top + (bottom - top) * f.y;
  }
  float4 main(float2 p) {
    float4 current = canvas.eval(p);
    float reach = coverage.eval(p).g;
    if (reach <= 0) return current;
    float4 seenPixel = backdrop > 0 ? seen.eval(p) : current;
    float4 paint;
    if (dull > 0) {
      paint = carried.eval(float2(.5));
    } else {
      paint = blurring > 0 ? blurred(p) : held.eval(p);
      if (softening > 0) {
        // A uniform pool holds this pixel's own straight color: its hue stays exact.
        float4 pooled = mean.eval(float2(.5));
        if (mean.eval(float2(1.5, .5)).x > 0 && paint.a > 0 && pooled.a > 0) {
          float alpha = (1 - softening) * paint.a + softening * pooled.a;
          paint = float4(clamp(paint.rgb / paint.a, 0, 1) * alpha, alpha);
        } else {
          paint = pigmentMix(paint, pooled, softening);
        }
      }
    }
    paint = pigmentMix(paint, fresh, freshAmount);
    float contact = clamp(reach * strength, 0, 1);
    float w = contact;
    if (continuing > 0) w = contact >= 1 ? 1 : oneMinusExp(logOneMinus(contact) * max(travel, 1e-9) / .05);
    float4 next = seenPixel + (paint - seenPixel) * w;
    if (backdrop > 0) next = next == seenPixel ? current : solveLayer(next, current, under.eval(p));
    next.a = clamp(next.a, 0, 1);
    next.rgb = clamp(next.rgb, float3(0), float3(next.a));
    return nearest(next);
  }
)";

// Smudge: what the brush sees moves toward what it saw one step behind, where the
// previous dab reached. Canvas, seen and under cover the dab rect and that step;
// coverage covers the rect alone.
constexpr char kSmudge[] = R"(
  uniform shader canvas; uniform shader seen; uniform shader under; uniform shader coverage;
  uniform float2 readOffset; uniform float2 shift; uniform float4 previous; uniform float strength; uniform float backdrop;
  float4 main(float2 p) {
    float2 q = p + readOffset;
    float4 current = canvas.eval(q);
    float reach = coverage.eval(p).g;
    float2 behind = q - shift;
    if (reach <= 0 || behind.x < previous.x || behind.y < previous.y || behind.x >= previous.z || behind.y >= previous.w) return current;
    float4 seenPixel = backdrop > 0 ? seen.eval(q) : current;
    float4 next = seenPixel + (seen.eval(behind) - seenPixel) * reach * strength;
    if (backdrop > 0) next = next == seenPixel ? current : solveLayer(next, current, under.eval(q));
    next.a = clamp(next.a, 0, 1);
    next.rgb = clamp(next.rgb, float3(0), float3(next.a));
    return nearest(next);
  }
)";

// Liquify: one dab composed with the displacement so far, which maps a layer
// pixel to where its paint comes from (LiquifyField). A pixel's new source is
// where the dab moves it, then wherever that place took its paint from. Bloat
// and Pucker scale the offset from the center; Twirl turns it, in unit-disc space
// so it stays circular on screen; Reconstruct shrinks what is there, and what
// comes within a fraction of a pixel of nothing snaps to the original exactly.
constexpr char kLiquifyField[] = R"(
  uniform shader field; uniform shader filtered; uniform shader coverage;
  uniform float2 windowOffset; uniform float2 center; uniform float2 offset;
  uniform float kind; uniform float amount; uniform float strength;
  uniform float4 toDisc; uniform float4 toPixels;
  float2 decode(float4 v) { return v.rg + v.ba; }
  float4 encode(float2 d) {
    if (dot(d, d) < 1.0 / 4096.0) return float4(0);
    float2 whole = floor(d / 16 + .5) * 16;
    return float4(whole, d - whole);
  }
  float4 main(float2 p) {
    float2 q = p + windowOffset;
    float4 before = field.eval(q);
    float covered = coverage.eval(p).g;
    if (covered <= 0) return before;
    // Eased at both ends: a corner in the falloff would kink lines at the brush's edge.
    float weight = covered * covered * (3 - 2 * covered) * strength;
    if (kind > 2.5) return encode(decode(before) * (1 - amount * weight));
    float2 moved = offset * weight;
    float2 fromCenter = p - center;
    if (kind > 1.5) {
      float angle = amount * weight;
      float c = cos(angle), s = sin(angle);
      float u = toDisc.x * fromCenter.x + toDisc.z * fromCenter.y;
      float v = toDisc.y * fromCenter.x + toDisc.w * fromCenter.y;
      float turnedU = c * u - s * v, turnedV = s * u + c * v;
      moved = float2(toPixels.x * turnedU + toPixels.z * turnedV, toPixels.y * turnedU + toPixels.w * turnedV) - fromCenter;
    } else if (kind > .5) {
      moved = fromCenter * amount * weight;
    }
    return encode(moved + decode(filtered.eval(q + moved)));
  }
)";

// Liquify: the session's origin at each pixel's source, Catmull-Rom filtered from
// nine bilinear fetches; only this resampling ever touches the picture, however
// many dabs the displacement took. An undisplaced pixel is its origin exactly: it
// reads the nearest-sampled child, as filtering can leak a sliver of a neighbour
// even at a texel's center. The field pass reads itself the same way.
constexpr char kLiquifyResult[] = R"(
  uniform shader field; uniform shader origin; uniform shader filtered; uniform float2 textureOffset;
  float4 main(float2 p) {
    float2 q = p + textureOffset;
    float4 d = field.eval(q);
    if (d == float4(0)) return origin.eval(q);
    float2 at = q + d.rg + d.ba - .5;
    float2 base = floor(at);
    float2 f = at - base;
    float2 w0 = f * (-.5 + f * (1 - .5 * f));
    float2 w1 = 1 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (.5 + f * (2 - 1.5 * f));
    float2 w3 = f * f * (-.5 + .5 * f);
    float2 w12 = w1 + w2;
    float2 p0 = base - .5;
    float2 p12 = base + .5 + w2 / w12;
    float2 p3 = base + 2.5;
    float4 c = filtered.eval(float2(p0.x, p0.y)) * w0.x * w0.y + filtered.eval(float2(p12.x, p0.y)) * w12.x * w0.y +
        filtered.eval(float2(p3.x, p0.y)) * w3.x * w0.y +
        filtered.eval(float2(p0.x, p12.y)) * w0.x * w12.y + filtered.eval(float2(p12.x, p12.y)) * w12.x * w12.y +
        filtered.eval(float2(p3.x, p12.y)) * w3.x * w12.y +
        filtered.eval(float2(p0.x, p3.y)) * w0.x * w3.y + filtered.eval(float2(p12.x, p3.y)) * w12.x * w3.y +
        filtered.eval(float2(p3.x, p3.y)) * w3.x * w3.y;
    c.a = clamp(c.a, 0, 1);
    c.rgb = clamp(c.rgb, float3(0), float3(c.a));
    return nearest(c);
  }
)";

// paint_blur::blur: the carried paint averaged onto cells of `factor` pixels,
// edge pixels extended beyond the dab rect.
constexpr char kBlurDown[] = R"(
  uniform shader held; uniform float2 cellOrigin; uniform float factor; uniform float4 rect;
  float4 main(float2 p) {
    float2 cell = cellOrigin + floor(p);
    float4 sum = float4(0);
    for (int j = 0; j < 16; ++j) {
      if (float(j) >= factor) break;
      for (int i = 0; i < 16; ++i) {
        if (float(i) >= factor) break;
        float2 layer = clamp(cell * factor + float2(float(i), float(j)), rect.xy, rect.zw);
        sum += held.eval(layer - rect.xy + .5);
      }
    }
    return nearest(sum / (factor * factor));
  }
)";

// paint_blur's three box passes of radius r along a direction, as one pass:
// their kernel counts the ways three offsets in [-r, r] reach each tap. The
// grid's halo exceeds the 3 r reach, so edge clamping never reaches the cells
// that are kept.
constexpr char kBlurBox[] = R"(
  uniform shader source; uniform float2 direction; uniform float radius; uniform float2 size;
  float triangle(float x) { return x < 0 ? 0 : (x + 1) * (x + 2) / 2; }
  float4 main(float2 p) {
    float n = 2 * radius + 1;
    float4 sum = float4(0);
    for (int k = 0; k < 385; ++k) {
      float m = float(k);
      if (m > 6 * radius) break;
      float ways = triangle(m) - 3 * triangle(m - n) + 3 * triangle(m - 2 * n) - triangle(m - 3 * n);
      sum += source.eval(clamp(p + direction * (m - 3 * radius), float2(.5), size - .5)) * ways;
    }
    return nearest(sum / (n * n * n));
  }
)";

// Pooled quantities travel as F16 mantissa and exponent pairs, two per texel:
// F16 keeps neither their range (absorption spans ten decades) nor subnormal
// sums, which GPUs may flush to zero. Quantity q is in texel q / 2 of its
// block; 0 weight, 1 alpha, 2 concentration and 3-40 absorption sum, 41-43
// take the least and 44-46 the greatest straight color.
constexpr char kPooled[] = R"(
  float2 encode(float v) {
    if (v == 0) return float2(0);
    float e = floor(log2(abs(v))) + 1, m = v * exp2(-e);
    if (abs(m) >= 1) { e += 1; m *= .5; } else if (abs(m) < .5) { e -= 1; m *= 2; }
    return float2(sign(m) * floor(abs(m) * 2048 + .5) / 2048, e);
  }
  float decode(float2 t) { return t.x * exp2(t.y); }
  float startOf(float q) { return q < 41 ? 0 : q < 44 ? 2 : -1; }
  float combine(float q, float a, float b) { return q < 41 ? a + b : q < 44 ? min(a, b) : max(a, b); }
)";

// The dab's coverage (mask, mask in the selection) and, where it reaches, the
// pooled paint's pigment luminance (the 38-band reflectance weighted by Y) as a
// half and what that half lost: pooling then needs only its own two bands.
constexpr char kCoverageLuminance[] = R"(
  uniform shader coverage; uniform shader paint;
  float4 main(float2 p) {
    float4 mask = coverage.eval(p);
    float4 c = paint.eval(p);
    if (mask.r <= 0 || c.a <= 0) return float4(mask.rg, 0, 0);
    float4 l, h;
    pigmentBases(clamp(c.rgb / c.a, 0, 1), l, h);
    float luminance = 0;
    for (int i = 0; i < 38; ++i)
      luminance += max(dot(l, pigmentBasesA[i]) + dot(h, pigmentBasesB[i]), minimumReflectance) * pigmentRgbY[i].w;
    float high = nearest(float3(luminance)).x;
    return float4(mask.rg, high, nearest(float3(luminance - high)).x);
  }
)";

// paint_pigment::Average over blocks of 4 x 4 window pixels, weighted by the
// dab's mask. Texel column b * groups + g holds quantities 2 g and 2 g + 1 of
// block b; sums are block means. Small blocks keep the work spread over many
// short GPU threads, and a block's groups side by side read its pixels once
// through the texture cache; the coarser levels only add.
constexpr char kReduceFirst[] = R"(
  uniform shader paint; uniform shader coverage; uniform float groups; uniform float2 size;
  float contribution(float q, float weight, float4 c, float3 color, float luminance, float k) {
    if (q == 0) return weight;
    if (q == 1) return weight * c.a;
    if (q == 2) return weight * c.a * luminance;
    if (q < 41) return weight * c.a * luminance * k;
    float channel = q < 44 ? q - 41 : q - 44;
    return channel == 0 ? color.r : channel == 1 ? color.g : color.b;
  }
  float4 main(float2 p) {
    float column = floor(p.x), row = floor(p.y);
    float block = floor(column / groups), group = column - block * groups;
    float q0 = group * 2, q1 = q0 + 1;
    float2 v = float2(startOf(q0), startOf(q1));
    bool spectral = q0 <= 40 && q1 >= 2;
    // The group's two bands, chosen once: arrays index only by the loop index.
    float4 a0 = float4(0), b0 = float4(0), a1 = float4(0), b1 = float4(0);
    for (int i = 0; i < 38; ++i) {
      float band = float(i) + 3;
      if (band == q0) { a0 = pigmentBasesA[i]; b0 = pigmentBasesB[i]; }
      if (band == q1) { a1 = pigmentBasesA[i]; b1 = pigmentBasesB[i]; }
    }
    bool band0 = q0 >= 3 && q0 <= 40, band1 = q1 >= 3 && q1 <= 40;
    for (int y = 0; y < 4; ++y)
      for (int x = 0; x < 4; ++x) {
        float2 q = float2(block * 4 + float(x), row * 4 + float(y)) + .5;
        if (q.x > size.x || q.y > size.y) continue;
        float4 covered = coverage.eval(q);
        float weight = covered.r;
        if (weight <= 0) continue;
        float4 c = paint.eval(q);
        if (c.a <= 0) {
          if (q0 == 0) v.x += weight;
          continue;
        }
        float3 color = clamp(c.rgb / c.a, 0, 1);
        float k0 = 0, k1 = 0;
        float luminance = covered.b + covered.a;
        if (spectral) {
          float4 l, h;
          pigmentBases(color, l, h);
          float r0 = max(dot(l, a0) + dot(h, b0), minimumReflectance), r1 = max(dot(l, a1) + dot(h, b1), minimumReflectance);
          if (band0) k0 = (1 - r0) * (1 - r0) / (2 * r0);
          if (band1) k1 = (1 - r1) * (1 - r1) / (2 * r1);
        }
        v.x = combine(q0, v.x, contribution(q0, weight, c, color, luminance, k0));
        v.y = combine(q1, v.y, contribution(q1, weight, c, color, luminance, k1));
      }
    if (q0 < 41) v.x /= 16;
    if (q1 < 41) v.y /= 16;
    return float4(encode(v.x), encode(v.y));
  }
)";

constexpr char kReduceNext[] = R"(
  uniform shader partial; uniform float blocksIn; uniform float rowsIn; uniform float groups;
  float4 main(float2 p) {
    float column = floor(p.x), row = floor(p.y);
    float block = floor(column / groups), group = column - block * groups;
    float q0 = group * 2, q1 = q0 + 1;
    float2 v = float2(startOf(q0), startOf(q1));
    for (int y = 0; y < 8; ++y) {
      if (row * 8 + float(y) >= rowsIn) break;
      for (int x = 0; x < 8; ++x) {
        float2 child = float2(block * 8 + float(x), row * 8 + float(y));
        if (child.x >= blocksIn) break;
        float4 t = partial.eval(float2(child.x * groups + group, child.y) + .5);
        v = float2(combine(q0, v.x, decode(t.xy)), combine(q1, v.y, decode(t.zw)));
      }
    }
    if (q0 < 41) v.x /= 64;
    if (q1 < 41) v.y /= 64;
    return float4(encode(v.x), encode(v.y));
  }
)";

// The pooled color in texel 0, and in texel 1 whether every pooled pixel had
// the same straight color (which then keeps its exact hue).
constexpr char kReduceColor[] = R"(
  uniform shader partial;
  float quantity(float q) {
    float4 t = partial.eval(float2(floor(q / 2) + .5, .5));
    return q - 2 * floor(q / 2) == 0 ? decode(t.xy) : decode(t.zw);
  }
  float4 main(float2 p) {
    float weight = quantity(0), amount = quantity(1), concentration = quantity(2);
    float3 low = float3(quantity(41), quantity(42), quantity(43)), high = float3(quantity(44), quantity(45), quantity(46));
    bool same = amount > 0 && low == high;
    if (p.x > 1) return float4(same ? 1 : 0, 0, 0, 0);
    if (amount <= 0) return float4(0);
    float alpha = amount / weight;
    if (same) return nearest(float4(low * alpha, alpha));
    float3 rgb = float3(0);
    for (int i = 0; i < 38; ++i) {
      float k = quantity(float(i) + 3) / concentration;
      rgb += pigmentRgbY[i].xyz / (1 + k + sqrt(k * (k + 2)));
    }
    return nearest(float4(clamp(rgb, 0, 1) * alpha, alpha));
  }
)";

constexpr char kMixImages[] = R"(
  uniform shader first; uniform shader second; uniform float amount;
  float4 main(float2 p) { return nearest(pigmentMix(first.eval(p), second.eval(p), amount)); }
)";

// Publication: composite_feedback's PaintTile::set_pixel of the working value,
// read back as the 16-bit copy the CPU keeps. Pixels at their original working
// value keep the bytes they had before the stroke. Coordinates are tile pixels.
constexpr char kPublish[] = R"(
  uniform shader working; uniform shader original; uniform shader before;
  uniform float2 slot; uniform float bytes8; uniform float unit;  // slot: the tile's place in the working page
  // paint_dither: the 16 x 16 Bayer threshold.
  float dither(float2 p) {
    float2 c = mod(floor(p), 16);
    float value = 0, weight = 64;
    for (int bit = 0; bit < 4; ++bit) {
      float2 b = mod(c, 2);
      value += abs(b.x - b.y) * weight * 2 + b.y * weight;
      c = floor(c / 2);
      weight /= 4;
    }
    return (value + .5) / 256;
  }
  // Linear to sRGB in 0..255 units.
  float encode(float c) { return 255 * (c <= .0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - .055); }
  float4 main(float2 p) {
    float4 w = working.eval(p + slot);
    if (w == original.eval(p)) return before.eval(p);
    float4 v = floor(clamp(w, 0, 1) * 65535 + .5) * unit;
    float alpha = clamp(v.a, 0, 1);
    if (bytes8 <= 0) return nearest(float4(clamp(v.rgb, float3(0), float3(alpha)), alpha));
    // PaintTile::encode_rgba8: color unpremultiplied by the exact alpha.
    float t = dither(p);
    float a8 = floor(clamp(alpha * 255 + t, 0, 255));
    if (a8 <= 0) return float4(0);
    float3 c = clamp(v.rgb * (1 / alpha), 0, 1);
    return float4(floor(clamp(float3(encode(c.r), encode(c.g), encode(c.b)) + t, 0, 255)), a8) / 255;
  }
)";

constexpr char kCopy[] = R"(
  uniform shader source;
  float4 main(float2 p) { return source.eval(p); }
)";

constexpr char kProtectAlpha[] = R"(
  half4 main(half4 src, half4 dst) {
    float4 written = float4(src), kept = float4(dst);
    // Transparent pixels stay transparent; a pixel the write cleared keeps its color.
    if (kept.a <= 0 || written.a <= 0) return dst;
    return half4(float4(written.rgb * (kept.a / written.a), kept.a));
  }
)";

sk_sp<SkRuntimeEffect> compile_blender(const char* name, const char* source) {
  auto compiled = SkRuntimeEffect::MakeForBlender(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Paint mixing %s: %s\n", name, compiled.errorText.c_str());
  return std::move(compiled.effect);
}

sk_sp<SkRuntimeEffect> compile(const char* name, std::initializer_list<const char*> parts) {
  std::string source;
  for (const char* part : parts) source += part;
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!compiled.effect) std::fprintf(stderr, "Paint mixing %s: %s\n", name, compiled.errorText.c_str());
  return std::move(compiled.effect);
}

}  // namespace

bool Programs::valid() const noexcept {
  return seen && held && pickup && paint && smudge && liquify_field && liquify_result && blur_down && blur_box && coverage_luminance && reduce_first && reduce_next &&
         reduce_color && mix && publish && copy && protect_alpha;
}

const Programs& programs() {
  static const Programs result = [] {
    Programs out;
    out.seen = compile("seen", {kNearestF16Sksl, kLayer, kSeen});
    out.held = compile("held", {kCarried, kHeld});
    out.pickup = compile("pickup", {kNearestF16Sksl, kPigmentSksl, kMix, kCarried, kPickup});
    out.paint = compile("paint", {kNearestF16Sksl, kPigmentSksl, kMix, kLayer, kPaint});
    out.smudge = compile("smudge", {kNearestF16Sksl, kLayer, kSmudge});
    out.liquify_field = compile("liquify field", {kLiquifyField});
    out.liquify_result = compile("liquify result", {kNearestF16Sksl, kLiquifyResult});
    out.blur_down = compile("blur", {kNearestF16Sksl, kBlurDown});
    out.blur_box = compile("box", {kNearestF16Sksl, kBlurBox});
    out.coverage_luminance = compile("coverage luminance", {kNearestF16Sksl, kPigmentSksl, kCoverageLuminance});
    out.reduce_first = compile("pooling", {kPigmentSksl, kPooled, kReduceFirst});
    out.reduce_next = compile("pooling", {kPooled, kReduceNext});
    out.reduce_color = compile("pooled color", {kNearestF16Sksl, kPigmentSksl, kPooled, kReduceColor});
    out.mix = compile("mix", {kNearestF16Sksl, kPigmentSksl, kMix, kMixImages});
    out.publish = compile("publish", {kNearestF16Sksl, kPublish});
    out.copy = compile("copy", {kCopy});
    out.protect_alpha = compile_blender("protect alpha", kProtectAlpha);
    return out;
  }();
  return result;
}

int blend_kind(core::BlendMode mode) noexcept { return mode == core::BlendMode::add ? 1 : blend_code(mode) ? 2 : 0; }

int blend_code(core::BlendMode mode) noexcept {
  using enum core::BlendMode;
  switch (mode) {
    case pigment: return 1;
    case darken: return 2;
    case multiply: return 3;
    case color_burn: return 4;
    case linear_burn: return 5;
    case lighten: return 6;
    case screen: return 7;
    case color_dodge: return 8;
    case overlay: return 9;
    case soft_light: return 10;
    case hard_light: return 11;
    case vivid_light: return 12;
    case linear_light: return 13;
    case pin_light: return 14;
    case hard_mix: return 15;
    case difference: return 16;
    case exclusion: return 17;
    case subtract: return 18;
    case divide: return 19;
    case average: return 20;
    case negation: return 21;
    case reflect: return 22;
    case glow: return 23;
    case contrast_negate: return 24;
    default: return 0;
  }
}

}  // namespace vecto::renderer::paint_mix
