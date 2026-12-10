#pragma once
// The brush system's procedural grain functions in SkSL, shared by the brush
// texture mask (skia_brush_texture.cpp) and Crosshatch's Paint mode. The
// arithmetic mirrors src/geometry/brush_texture.cpp. procedural(kind, ...) takes
// a core::BrushTexture value as kind.

namespace vecto::renderer::detail {
inline constexpr char kBrushGrainSksl[] = R"(
  float hashRound(float2 p) {
    float3 p3 = fract(float3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
  }
  float hash(float2 p) {
    float first = hashRound(p);
    return hashRound(float2(p.y + first * 57.31, p.x - first * 31.7));
  }
  float noise(float2 q, float s) {
    float2 i = floor(q);
    float2 f = q - i;
    float2 o = float2(s + 213.7, 71.3);
    float2 c0 = i - 4096.0 * floor(i / 4096.0) + o;
    float2 c1 = (i + 1.0) - 4096.0 * floor((i + 1.0) / 4096.0) + o;
    float2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(c0), hash(float2(c1.x, c0.y)), u.x),
               mix(hash(float2(c0.x, c1.y)), hash(c1), u.x), u.y);
  }
  float fbm(float2 q, float s) {
    float value = 0.0, amplitude = 1.0, total = 0.0;
    for (int octave = 0; octave < 4; ++octave) {
      value += amplitude * noise(q, s + float(octave) * 19.1);
      total += amplitude; amplitude *= 0.5;
      q = float2(1.656 * q.x - 1.242 * q.y + 17.3, 1.242 * q.x + 1.656 * q.y + 9.1);
    }
    return value / total;
  }
  float streaks(float2 q, float s) {
    float value = 0.0, amplitude = 1.0, total = 0.0;
    for (int octave = 0; octave < 3; ++octave) {
      value += amplitude * noise(q + float2(float(octave) * 17.3, float(octave) * 9.1), s + float(octave) * 19.1);
      total += amplitude; amplitude *= 0.5; q *= 2.0;
    }
    return value / total;
  }
  float2 warp(float2 q, float s, float amount) {
    float wx = fbm(q * 0.5 + float2(5.2, 1.3), s + 41.0) - 0.5;
    float wy = fbm(q * 0.5 + float2(1.7, 9.2), s + 43.0) - 0.5;
    return q + amount * float2(wx, wy);
  }
  float cellular(float2 q, float s) {
    float2 i = floor(q);
    float2 f = q - i;
    float nearest = 8.0;
    for (int j = -1; j <= 1; ++j) {
      for (int k = -1; k <= 1; ++k) {
        float2 c = i + float2(float(k), float(j));
        c = c - 4096.0 * floor(c / 4096.0) + float2(s + 213.7, 71.3);
        float2 p = float2(float(k) + hash(c), float(j) + hash(c + float2(19.19, 7.73))) - f;
        float size = 0.45 + 0.9 * hash(c + float2(3.3, 5.9));
        nearest = min(nearest, length(p) / size);
      }
    }
    return nearest;
  }
  float tooth(float2 q, float s) {
    q = warp(q, s, 0.6);
    return 0.55 * cellular(q, s) + 0.3 * cellular(q * 2.3 + float2(7.1, 3.7), s + 5.0) + 0.15 * fbm(q * 6.0, s + 9.0);
  }
  float procedural(float kind, float2 r, float s, float edge, float pressure) {
    float fray = smoothstep(0.35, 0.9, edge);
    float press = (0.55 - pressure) * 0.25;
    if (kind < 0.5) return smoothstep(0.12, 0.5, tooth(r * 9.0, s));
    if (kind < 1.5) return smoothstep(0.2 + 0.1 * fray + 0.5 * press, 0.32 + 0.1 * fray + 0.5 * press, tooth(r * 7.0, s));
    if (kind < 2.5) return smoothstep(0.18 + 0.1 * fray, 0.42 + 0.1 * fray, 0.75 * tooth(r * 5.0, s) + 0.25 * streaks(float2(r.x * 0.8, r.y * 9.0), s + 3.0));
    if (kind < 3.5) return 0.5 + 0.5 * fbm(warp(r, s, 1.2) * 6.0, s);
    if (kind < 4.5) {
      float2 w = warp(r, s, 0.25);
      return smoothstep(0.3, 0.7, streaks(float2(w.x * 2.5, w.y * 24.0), s)) * (0.55 + 0.45 * smoothstep(0.15, 0.45, tooth(r * 6.0, s + 11.0)));
    }
    if (kind > 5.5) {
      float edgeFray = smoothstep(0.5, 1.0, edge);
      float patchShift = 0.07 * (2.0 * fbm(r * 0.8 + float2(3.1, 1.7), s + 77.0) - 1.0);
      float voids = 0.12 * (1.0 - smoothstep(0.08, 0.22, cellular(r * 1.6 + float2(9.3, 2.1), s + 81.0)));
      float h = tooth(r * 7.0, s) - voids;
      float t = 0.31 + 0.3 * edgeFray + patchShift + press;
      return smoothstep(t, t + 0.06, h);
    }
    float n = fbm(warp(r * 1.5, s, 1.4), s);
    float granules = 0.75 + 0.25 * smoothstep(0.0, 0.3, cellular(r * 18.0, s + 7.0));
    return (0.35 + 0.65 * n * n) * granules;
  }
)";
}  // namespace vecto::renderer::detail
