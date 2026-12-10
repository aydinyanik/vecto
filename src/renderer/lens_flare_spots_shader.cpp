#include "lens_flare_spots_shader.hpp"

#include <stdexcept>
#include <string>

// Bright Spots (LF-4b) detection rules. Every value is a pure function of the current
// input and the FX values, so a direct seek equals playback; nothing is carried from
// another frame. Soft edges (`soft`, the Stability knee) keep spots that move or flicker
// from popping:
// - a spot is a cell's brightest analysis texel (max-pooled, so a one-pixel highlight
//   keeps its brightness), measured on the mean-pooled image around it: its centre
//   (sub-texel luminance centroid for small spots, the outline's centre for large ones),
//   its area and its background;
// - flat bright regions are not spots: a spot must rise well above the darkest of four
//   rings around it (out to two cells), and its outline (where the mean level falls half
//   way from that floor to its top) must be at most two cells across along each of four
//   axes, so a lit sign, a bright sky or a long neon line gives no lattice of lights (a
//   lit window up to two cells wide is one spot at its centre);
// - the cell whose interior holds the spot's centre owns it; across a cell edge the two
//   cells share it over the Stability margin (weights sum to 1), so a moving spot hands
//   over without a jump;
// - Threshold is a soft knee on the peak luminance;
// - Min Spacing suppresses a spot by every brighter spot closer than Min Spacing (equal
//   spots: the earlier cell wins; cross-faded as their brightness changes), then again
//   by the survivors only;
// - Max Lights keeps the brightest (ties in cell order) and fades the last kept light
//   as the next one approaches its brightness.
namespace vecto::renderer::detail {
namespace {
constexpr const char* kPool = R"(
  uniform shader source;
  uniform float3 toX;
  uniform float3 toY;
  uniform float4 grid;
  uniform float2 stage;

  const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

  float2 pixel(float2 a) {
    return float2(dot(toX, float3(a, 1.0)), dot(toY, float3(a, 1.0)));
  }

  half4 main(float2 t) {
    float2 a = grid.xy + floor(t) * grid.z;
    float2 p0 = pixel(a);
    float2 p1 = pixel(a + float2(grid.z, 0.0));
    float2 p2 = pixel(a + float2(0.0, grid.z));
    float2 p3 = pixel(a + float2(grid.z));
    float2 lo = max(min(min(p0, p1), min(p2, p3)), float2(0.0));
    float2 hi = min(max(max(p0, p1), max(p2, p3)), stage);
    if (hi.x <= lo.x || hi.y <= lo.y) return grid.w < 0.5 ? half4(0.0, 0.0, 0.5, 0.5) : half4(0.0, 0.0, 0.0, 1.0);
    float2 n = clamp(ceil(hi - lo), float2(1.0), float2(16.0));
    float2 step = (hi - lo) / n;
    float peak = 0.0;
    float energy = 0.0;
    float2 moment = float2(0.0);
    float3 sum = float3(0.0);
    float count = 0.0;
    for (int j = 0; j < 16; ++j) {
      if (float(j) >= n.y) break;
      for (int i = 0; i < 16; ++i) {
        if (float(i) >= n.x) break;
        float2 uv = (float2(float(i), float(j)) + 0.5) / n;
        float3 c = max(float3(source.eval(lo + uv * (hi - lo)).rgb), float3(0.0));
        float l = dot(c, kLuma);
        peak = max(peak, l);
        energy += l;
        moment += l * uv;
        sum += c;
        count += 1.0;
      }
    }
    if (grid.w > 0.5) return half4(half3(sum / count), 1.0);
    float2 centroid = energy > 1e-9 ? moment / energy : float2(0.5);
    return half4(half(peak), half(energy / count), half(centroid.x), half(centroid.y));
  }
)";

constexpr const char* kCells = R"(
  uniform shader peaks;
  uniform shader levels;
  uniform float4 cellInfo;
  uniform float4 extent;
  uniform float4 detect;

  float ownAxis(float v, float a, float b, float m) {
    if (m <= 0.0) return v >= a && v < b ? 1.0 : 0.0;
    return clamp(0.5 + min(v - a, b - v) / (2.0 * m), 0.0, 1.0);
  }

  // How much of a spot centred at v the cell owns; the frame's outer edges have no
  // neighbour to hand over to.
  float own(float2 v, float2 cell, float2 a, float2 b) {
    float m = cellInfo.y;
    float left = cell.x < 0.5 ? -1e9 : a.x;
    float top = cell.y < 0.5 ? -1e9 : a.y;
    float right = cell.x > cellInfo.z - 1.5 ? 1e9 : b.x;
    float bottom = cell.y > cellInfo.w - 1.5 ? 1e9 : b.y;
    return ownAxis(v.x, left, right, m) * ownAxis(v.y, top, bottom, m);
  }

  bool outside(float2 t) {
    return t.x < 0.0 || t.y < 0.0 || t.x > extent.z || t.y > extent.w;
  }

  half4 main(float2 c) {
    float index = floor(c.x);
    float2 cell = float2(mod(index, cellInfo.z), floor(index / cellInfo.z));
    float side = cellInfo.x;
    float margin = cellInfo.y;
    float2 a = cell * side;
    float2 b = a + side;
    float2 nominal = 0.5 * (a + min(b, extent.zw));
    float2 lo = max(floor(a - margin), float2(0.0));
    float2 hi = min(ceil(b + margin), extent.xy);

    // The brightest texel the cell may own.
    float best = -1.0;
    float2 at = floor(nominal) + 0.5;
    for (int j = 0; j < 64; ++j) {
      float y = lo.y + float(j);
      if (y >= hi.y) break;
      for (int i = 0; i < 64; ++i) {
        float x = lo.x + float(i);
        if (x >= hi.x) break;
        float2 t = float2(x, y) + 0.5;
        float score = float(peaks.eval(t).r) * own(t, cell, a, b);
        if (score > best) {
          best = score;
          at = t;
        }
      }
    }
    float peak = float(peaks.eval(at).r);
    if (peak <= 1e-6) return half4(0.0);

    // Background: the mean level on rings around the spot. The nearest ring is the local
    // background of a small spot; the darkest of four rings out to two cells is the floor
    // a spot must rise from (a flat bright region has no darker ring nearby).
    float background = 0.0;
    float floorLevel = 1e9;
    for (int r = 0; r < 4; ++r) {
      float radius = r == 0 ? 4.5 : min(4.5 * pow(2.0, float(r)), 2.0 * side);
      float ring = 0.0;
      for (int k = 0; k < 16; ++k) {
        float angle = 0.39269908 * float(k);
        ring += float(levels.eval(at + radius * float2(cos(angle), sin(angle))).g);
      }
      if (r == 0) background = ring / 16.0;
      floorLevel = min(floorLevel, ring / 16.0);
    }

    // Small spots: the luminance centroid and area over a 9 x 9 window.
    float top = 0.0;
    float2 core = at;
    float total = 0.0;
    float2 moment = float2(0.0);
    for (int j = -4; j <= 4; ++j) {
      for (int i = -4; i <= 4; ++i) {
        float2 t = at + float2(float(i), float(j));
        if (outside(t)) continue;
        half4 v = peaks.eval(t);
        if (i >= -1 && i <= 1 && j >= -1 && j <= 1 && float(v.g) > top) {
          top = float(v.g);
          core = t;
        }
        float w = max(float(v.g) - background, 0.0);
        total += w;
        moment += w * (floor(t) + float2(v.ba));
      }
    }
    float2 centroid = total > 1e-9 ? moment / total : at;
    float smallArea = total / max(peak - background, 1e-4);

    // Large spots: march the outline from the brightest mean texel (inside the spot, not
    // on its rim) in eight directions (to half the top level, at
    // most two cells); an outline that stays open is a region, not a spot.
    float level = floorLevel + 0.5 * (top - floorLevel);
    float steps = 2.0 * side;
    float reach = 0.0;
    // The outline's centre from the four axis directions (k = 0, 2, 4, 6): exact for
    // discs and axis-aligned shapes, so every cell that sees a large spot finds the same
    // centre and only the cell holding it keeps the light.
    float2 lean = float2(0.0);
    float open = 0.0;
    float spanA = 0.0;
    float spanB = 0.0;
    float spanC = 0.0;
    float spanD = 0.0;
    for (int k = 0; k < 8; ++k) {
      float angle = 0.78539816 * float(k);
      float2 dir = float2(cos(angle), sin(angle));
      float previous = top;
      float e = steps;
      for (int s = 1; s <= 64; ++s) {
        if (float(s) > steps) break;
        float2 q = core + dir * float(s);
        if (outside(q)) {
          e = float(s) - 1.0;
          break;
        }
        float v = float(levels.eval(q).g);
        if (v < level) {
          e = float(s) - 1.0 + clamp((previous - level) / max(previous - v, 1e-6), 0.0, 1.0);
          break;
        }
        previous = v;
      }
      reach += e;
      if (k == 0) lean.x += e;
      if (k == 4) lean.x -= e;
      if (k == 2) lean.y += e;
      if (k == 6) lean.y -= e;
      // The outline's width along each of the four axes: this direction and the
      // opposite one (k and k + 4).
      if (k == 0 || k == 4) spanA += e;
      if (k == 1 || k == 5) spanB += e;
      if (k == 2 || k == 6) spanC += e;
      if (k == 3 || k == 7) spanD += e;
    }
    open = smoothstep(0.75 * steps, steps, spanA) + smoothstep(0.75 * steps, steps, spanB) +
        smoothstep(0.75 * steps, steps, spanC) + smoothstep(0.75 * steps, steps, spanD);
    float radius = reach / 8.0;
    float big = smoothstep(2.5, 4.5, radius);
    float2 position = clamp(mix(centroid, core + 0.5 * lean, big), float2(0.0), extent.zw);
    float area = mix(smallArea, 3.14159265 * radius * radius, big);

    float contrast = (top - floorLevel) / max(top, 1e-6);
    float isolated = (1.0 - smoothstep(0.25, 1.0, open)) * smoothstep(0.25, 0.5, contrast);
    float bright = smoothstep(detect.x - detect.y, detect.x + detect.y, peak);
    float owned = own(position, cell, a, b);
    // Mode 1: the radius of a disc of the spot's area (artboard units), its peak and the
    // cell's share of it.
    if (detect.w > 0.5)
      return half4(half(sqrt(max(area, 0.0) / 3.14159265) * detect.z), half(peak), half(owned), 1.0);
    float weight = bright * isolated * owned;
    float2 shift = (position - nominal) * detect.z;
    return half4(half(shift.x), half(shift.y), half(peak * bright * isolated), half(weight));
  }
)";

// Shared by the passes over cells: a cell's centre in artboard units from the frame
// origin (the last column and row reach past the frame: the middle of the part inside).
constexpr const char* kNominal = R"(
  float2 cellOf(float index, float columns) {
    return float2(mod(index, columns), floor(index / columns));
  }

  float2 nominalOf(float2 cell, float side, float2 frame) {
    float2 a = cell * side;
    return 0.5 * (a + min(a + side, frame));
  }
)";

constexpr const char* kSpacing = R"(
  uniform shader cand;
  uniform shader detail;
  uniform shader first;
  uniform float4 grid;
  uniform float4 spacing;
  uniform float texel;
$NOMINAL$
  half4 main(float2 c) {
    float index = floor(c.x);
    float2 cell = cellOf(index, grid.x);
    half4 me = cand.eval(float2(index + 0.5, 0.5));
    float w = float(me.a);
    if (w <= 0.0) return half4(0.0, 0.0, 0.0, 1.0);
    float s = float(me.b);
    float2 p = nominalOf(cell, grid.z, spacing.xy) + float2(me.rg);
    float factor = 1.0;
    float count = grid.x * grid.y;
    for (int j = 0; j < 256; ++j) {
      float other = float(j);
      if (other >= count) break;
      if (other == index) continue;
      half4 o = cand.eval(float2(other + 0.5, 0.5));
      float wo = float(o.a);
      if (wo <= 0.0) continue;
      float d = distance(nominalOf(cellOf(other, grid.x), grid.z, spacing.xy) + float2(o.rg), p);
      // The same spot, shared by two cells across their edge.
      if (d < 1.5 * texel) continue;
      float near = 1.0 - smoothstep(0.75 * spacing.z, spacing.z, d);
      if (near <= 0.0) continue;
      // Equal spots: the earlier cell wins; the cross-fade follows brightness changes.
      float bias = other < index ? spacing.w : -spacing.w;
      float dominant = smoothstep(-spacing.w, spacing.w, (float(o.b) - s) / max(s, 1e-6) + bias);
      // A cell's share of a spot it hands over suppresses only by that share.
      dominant *= float(detail.eval(float2(other + 0.5, 0.5)).b);
      if (grid.w > 0.5) dominant *= clamp(float(first.eval(float2(other + 0.5, 0.5)).r) / wo, 0.0, 1.0);
      factor *= 1.0 - near * dominant;
    }
    return half4(half(w * factor), 0.0, 0.0, 1.0);
  }
)";

constexpr const char* kRank = R"(
  uniform shader weights;
  uniform shader detail;
  uniform float2 grid;

  float brightness(float index) {
    float2 at = float2(index + 0.5, 0.5);
    return float(weights.eval(at).r) * float(detail.eval(at).g);
  }

  half4 main(float2 c) {
    float index = floor(c.x);
    float f = brightness(index);
    if (f <= 0.0) return half4(9999.0, 0.0, 0.0, 1.0);
    float rank = 0.0;
    float count = grid.x * grid.y;
    for (int j = 0; j < 256; ++j) {
      float other = float(j);
      if (other >= count) break;
      if (other == index) continue;
      float g = brightness(other);
      if (g > f || (g == f && other < index)) rank += 1.0;
    }
    return half4(half(rank), half(f), 0.0, 1.0);
  }
)";

constexpr const char* kFinal = R"(
  uniform shader cand;
  uniform shader detail;
  uniform shader weights;
  uniform shader ranks;
  uniform shader colors;
  uniform float4 grid;
  uniform float4 frameSize;
  uniform float4 look;
  uniform float4 lightColor;
  uniform float2 reference;
$NOMINAL$
  half4 main(float2 c) {
    float index = floor(c.x);
    float2 at = float2(index + 0.5, 0.5);
    half4 me = cand.eval(at);
    float w = float(me.a);
    float2 shift = float2(me.rg);
    float w2 = float(weights.eval(at).r);
    half4 placed = ranks.eval(at);
    float rank = float(placed.r);
    float f = float(placed.g);
    float limit = frameSize.z;
    // The brightness of the first light Max Lights drops.
    float cut = 0.0;
    float count = grid.x * grid.y;
    for (int j = 0; j < 256; ++j) {
      float other = float(j);
      if (other >= count) break;
      half4 o = ranks.eval(float2(other + 0.5, 0.5));
      if (float(o.r) > limit - 0.5 && float(o.r) < limit + 0.5) cut = float(o.g);
    }
    float kept = f > 0.0 && rank < limit - 0.5
        ? smoothstep(0.0, lightColor.w, (f - cut) / max(f, 1e-6)) : 0.0;
    float weight = clamp(w2 * kept, 0.0, 1.0);
    if (reference.y > 1.5) {
      // The report: 1 spaced, 2 over Max Lights, 3 a light (0: no spot).
      float code = w <= 0.0 ? 0.0 : w2 < 0.05 * w ? 1.0 : rank > limit - 0.5 ? 2.0 : 3.0;
      return half4(half(shift.x), half(shift.y), half(code), half(weight));
    }
    half4 more = detail.eval(at);
    if (reference.y < 0.5) {
      float scaled = max(float(more.r), 0.0) / reference.x;
      float size = mix(1.0, clamp(scaled, 0.5, 2.0), look.w);
      return half4(half(shift.x), half(shift.y), half(size), half(weight));
    }
    // The spot's colour (mean colour around its centre, at full value), mixed in by
    // Color From Image; Intensity from Brightness scales by the rise above Threshold.
    float2 texelAt = (nominalOf(cellOf(index, grid.x), grid.z, frameSize.xy) + shift) / grid.w;
    float3 sum = float3(0.0);
    for (int j = -1; j <= 1; ++j) {
      for (int i = -1; i <= 1; ++i) sum += float3(colors.eval(texelAt + float2(float(i), float(j))).rgb);
    }
    float top = max(max(sum.r, sum.g), sum.b);
    float3 spot = top > 1e-6 ? sum / top : float3(1.0);
    float3 tint = mix(lightColor.rgb, spot, look.y);
    float peak = float(more.g);
    float rise = clamp((peak - look.x) / max(max(1.0 - look.x, 0.25 * look.x), 0.05), 0.0, 2.0);
    float gain = mix(1.0, rise, look.z);
    float full = frameSize.w < 0.5 || rank < 7.5 ? 1.0 : 0.0;
    return half4(half3(tint * gain), half(full));
  }
)";

constexpr const char* kVisibility = R"(
  uniform shader state;
  uniform shader coverage;
  uniform shader fieldMap;
  uniform int useCoverage;
  uniform int useFields;
  uniform float4 coverageMap;
  uniform float4 fieldFrame;
  uniform float4 grid;
  uniform float4 extra;
  uniform float2 shiftBy;
  uniform float4 points[16];
$NOMINAL$
  float blocked(float2 w) {
    float mask = useCoverage != 0 ? float(coverage.eval((w - coverageMap.xy) * coverageMap.z).a) : 0.0;
    float field = useFields != 0 ? float(fieldMap.eval((w - fieldFrame.xy) * fieldFrame.zw + 0.5).r) : 0.0;
    return 1.0 - (1.0 - clamp(mask, 0.0, 1.0)) * (1.0 - clamp(field, 0.0, 1.0));
  }

  half4 main(float2 p) {
    float index = floor(p.x);
    half4 st = state.eval(float2(index + 0.5, 0.5));
    if (float(st.a) <= 0.0) return half4(1.0, 0.5, 0.5, 1.0);
    float2 light = grid.zw + nominalOf(cellOf(index, grid.x), grid.y, extra.xy) + float2(st.rg) + shiftBy;
    float radius = extra.z * float(st.b);
    float visible = 0.0;
    float2 centroid = float2(0.0);
    for (int i = 0; i < 16; ++i) {
      float4 pair = points[i];
      float first = 1.0 - blocked(light + pair.xy * radius);
      float second = 1.0 - blocked(light + pair.zw * radius);
      visible += first + second;
      centroid += first * pair.xy + second * pair.zw;
    }
    float2 offset = visible > 1e-4 ? centroid / visible : float2(0.0);
    return half4(half(visible / 32.0), half(0.5 + 0.5 * offset.x), half(0.5 + 0.5 * offset.y), 1.0);
  }
)";

std::string with_nominal(const char* source) {
  std::string text(source);
  const std::string marker = "$NOMINAL$";
  if (const auto at = text.find(marker); at != std::string::npos) text.replace(at, marker.size(), kNominal);
  return text;
}

sk_sp<SkRuntimeEffect> compile(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(with_nominal(source).c_str()));
  if (!result.effect)
    throw std::runtime_error("Lens Flare Bright Spots shader unavailable: " + std::string(result.errorText.c_str()));
  return result.effect;
}
} // namespace

const SkRuntimeEffect& lens_flare_spot_effect(LensFlareSpotPass pass) {
  static const auto pool = compile(kPool);
  static const auto cells = compile(kCells);
  static const auto spacing = compile(kSpacing);
  static const auto rank = compile(kRank);
  static const auto finish = compile(kFinal);
  static const auto visibility = compile(kVisibility);
  switch (pass) {
    case LensFlareSpotPass::pool:
      return *pool;
    case LensFlareSpotPass::cells:
      return *cells;
    case LensFlareSpotPass::spacing:
      return *spacing;
    case LensFlareSpotPass::rank:
      return *rank;
    case LensFlareSpotPass::final:
      return *finish;
    case LensFlareSpotPass::visibility:
      break;
  }
  return *visibility;
}
} // namespace vecto::renderer::detail
