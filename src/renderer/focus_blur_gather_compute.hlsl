// Focus Blur (DOF-R2): the lens gather over the layered scene (P0).
//
// Every source sample spreads its light over its own iris footprint (focus_blur_iris.hlsli)
// at its own exact signed radius c_q. An output pixel sums what reaches it, each source
// weighted by its visibility along the physical ray through the lens point that
// connects them, and divides by the same sum of coverage (ray accounting):
//
//   out(p) = sum_q C_q PSF_q(p) V(p, q) / sum_q w_q PSF_q(p) V(p, q)
//
// Sources are the filled layers of P0 and the void (rays that hit nothing:
// colour 0) where the depth Image covers the raster but the render is transparent.
// An opaque render therefore keeps alpha 1 exactly, frame edges included, and
// pixels outside the depth Image pass through. Within |c| < 0.5 a source stays in its own pixel and blends C1 into
// the disc over [0.5, 1.5]; that own-pixel share uses the input pixel itself, so
// in-focus pixels are the input bit for bit.
//
// Large radii use coarser cells of one layer, never a smaller radius: a source
// draws at levels L and L + 1 with a C1 partition of unity in log2 |c|, both at
// the same radius, so only the sampling density changes. Lens parameters enter
// only through continuous functions; the tile culls skip work only where the
// layer bounds prove the skipped terms are exactly 0 or exactly 1. No atomics:
// every sum runs in a fixed order, so frames are reproducible.
//
// One ray meets a layer once, so a layer's share of a pixel's rays never exceeds 1,
// and it is exactly 1 where the layer covers the whole lens. Summed discs only
// approximate that: sources of different radii overlap unevenly on a sloped depth,
// and small discs on the pixel grid miss their area by up to a quarter along the
// contour where the layer crosses focus. Where layers mix, those swings would draw
// that contour as a thin line. So each source's total is rescaled to the layer's
// true ray share (see layerScale); this never changes the colour mix within a layer.
//
// Shares the cbuffer and the store layout of focus_blur_compute.hlsl; the job runs
// this program after the P0 passes.
// A Vulkan push-constant block takes no binding: register(b0) would decorate it with one,
// which is invalid SPIR-V.
#ifdef VECTO_SPIRV
[[vk::push_constant]] cbuffer Parameters {
#else
cbuffer Parameters : register(b0) {
#endif
  uint width, height, pitch, phase;
  uint inputBottomUp, depthBottomUp, lensBottomUp, lensBBottomUp;
  uint depthOffset, lensOffset, outputOffset, momentOffset;
  uint cutOffset, sampleOffset, fragOffset, layerOffset;
  uint layerPyramidOffset, levels, view, cellsAcross;
  // Bit 0: lens maps A and B. Bit 1: iris map. Bit 2: aperture. Bits 8 to 15: Blades.
  uint lensMaps;
  float bladeCurvature, irisRotation, irisAspect;
  float focusDistance, fStop, focalLength, sensorWidth;
  float blurScale, maximumBlur, unitMillimeters, imageWidthPixels;
};
#ifdef VECTO_SPIRV
[[vk::binding(0, 0)]]
#endif
// Not globallycoherent: threads never exchange data through the buffers within this
// program (the P0 passes' writes are visible after the barrier between passes), so
// loads stay cached.
RWByteAddressBuffer storage : register(u0);
#ifdef VECTO_SPIRV
[[vk::binding(1, 0)]]
#endif
RWByteAddressBuffer store : register(u1);

// ---------------------------------------------------------------- constants
static const float PI = 3.14159265;
static const uint LAYERS = 3;                 // LAYER_COUNT of focus_blur_compute.hlsl
static const uint SOURCES = LAYERS + 1;       // the layers and the void
static const uint VOID_SOURCE = LAYERS;
static const uint BATCH = 256;
static const uint LAYER_BYTES = 12;  // premultiplied colour (4 x f16), w
static const uint CELL_BYTES = 32;   // colour (4 x f16), balance (2 x f16), variance, wMean, wMin, wMax
// Depth ratios (log2 w) over which a nearer layer starts to block a farther
// source: the P0 edge ratios, 1 % to 3 % nearer.
static const float ORDER_LOW = 0.0144;
static const float ORDER_HIGH = 0.0426;
// Radius with lens maps, whose per-pixel values the tile bounds cannot know:
// the largest Maximum Blur.
static const float RADIUS_BOUND = 1024.0;

// Row bytes of a lens map, and where maps B and the iris map start; lensOffset is A.
// The job layout places them (focus_blur_layout in focus_blur_compute.cpp).
uint lensRowBytes() { return (width * 16 + 255) & ~255u; }
uint lensMapBytes() { return (lensMaps & 1) != 0 ? (height * lensRowBytes() + 511) & ~511u : 0u; }

// Quality tier: cells of a source level across its radius (R_min).
uint minimumCells() { return max(cellsAcross, 1u); }

// ---------------------------------------------------------------- image and store access
float4 unpackHalf4(uint2 bits) {
  return float4(f16tof32(bits.x), f16tof32(bits.x >> 16), f16tof32(bits.y), f16tof32(bits.y >> 16));
}
uint2 packHalf4(float4 value) {
  uint4 h = f32tof16(value);
  return uint2(h.x | (h.y << 16), h.z | (h.w << 16));
}
uint imageRow(uint y, uint bottomUp) { return bottomUp != 0 ? height - 1 - y : y; }
float4 beautyAt(uint2 p) { return unpackHalf4(storage.Load2(imageRow(p.y, inputBottomUp) * pitch + p.x * 8)); }
// How much of the pixel the depth Image covers (its drawn coverage). The scene, and
// with it the void behind transparent parts of a render, exists only there: outside
// the image nothing is known, so its frame edge never fades into transparency.
float imageCoverage(uint2 p) {
  return saturate(f16tof32(storage.Load(depthOffset + imageRow(p.y, depthBottomUp) * pitch + p.x * 8 + 4) >> 16));
}
void writeOutput(uint2 p, float4 value) { storage.Store2(outputOffset + p.y * pitch + p.x * 8, packHalf4(value)); }

uint pixelCount() { return width * height; }
uint layerAddress(uint layer, uint i) { return layerOffset + (layer * pixelCount() + i) * LAYER_BYTES; }
float4 loadLayerColor(uint layer, uint i) { return unpackHalf4(store.Load2(layerAddress(layer, i))); }
float loadLayerW(uint layer, uint i) { return asfloat(store.Load(layerAddress(layer, i) + 8)); }
float loadLayerAlpha(uint layer, uint i) { return f16tof32(store.Load(layerAddress(layer, i) + 4) >> 16); }

// Pyramid geometry: level l >= 1 has ceil(width / 2^l) x ceil(height / 2^l) cells.
// Level bases are computed once per group.
groupshared uint gsLevelBase[32];
uint2 levelSize(uint level) {
  if (level == 0) return uint2(width, height);
  return uint2(max(1u, (width + (1u << level) - 1) >> level), max(1u, (height + (1u << level) - 1) >> level));
}
uint cellAddress(uint layer, uint level, uint2 cell) {
  uint cells = gsLevelBase[levels + 1];
  return layerPyramidOffset + (layer * cells + gsLevelBase[level] + cell.y * levelSize(level).x + cell.x) * CELL_BYTES;
}

struct Cell {
  float4 color;     // mean premultiplied colour over the cell
  float2 balance;   // luminance-weighted centroid, pixels from the cell centre
  float variance;   // positional variance, pixels squared (both axes)
  float wMean, wMin, wMax;
};
Cell loadCell(uint layer, uint level, uint2 cell) {
  uint a = cellAddress(layer, level, cell);
  uint4 head = store.Load4(a), tail = store.Load4(a + 16);
  Cell c;
  c.color = unpackHalf4(head.xy);
  c.balance = float2(f16tof32(head.z), f16tof32(head.z >> 16));
  c.variance = asfloat(head.w);
  c.wMean = asfloat(tail.x);
  c.wMin = asfloat(tail.y);
  c.wMax = asfloat(tail.z);
  return c;
}

// ---------------------------------------------------------------- lens
// The thin lens at a pixel (focus_blur_lens in src/document/focus_blur.cpp):
// signed radius c(w) = gain (1 - focus w), soft-clamped to the maximum.
struct Lens {
  float gain;
  float focus;
  float maximum;
};
Lens makeLens(float focus, float stop, float focal, float sensor, float scale, float maximum) {
  float focusMm = focus * unitMillimeters;
  float gap = max(focusMm - focal, focal * 1e-3);
  Lens lens;
  lens.gain = 0.5 * (focal / stop) * focal / gap * (imageWidthPixels / sensor) * scale;
  lens.focus = focus;
  lens.maximum = maximum;
  return lens;
}
Lens uniformLens() { return makeLens(focusDistance, fStop, focalLength, sensorWidth, blurScale, maximumBlur); }
Lens lensAt(uint2 p) {
  if ((lensMaps & 1) == 0) return uniformLens();
  float4 a = asfloat(storage.Load4(lensOffset + imageRow(p.y, lensBottomUp) * lensRowBytes() + p.x * 16));
  float4 b = asfloat(storage.Load4(lensOffset + lensMapBytes() + imageRow(p.y, lensBBottomUp) * lensRowBytes() + p.x * 16));
  // A: focus distance, f-stop, focal length; B: sensor width, blur scale, maximum blur.
  return makeLens(a.x, max(a.y, 0.01), max(a.z, 0.01), max(b.x, 0.01), b.y, max(b.z, 1.0));
}
float softClamp(float radius, float maximum) {
  float knee = 0.7 * maximum, magnitude = abs(radius);
  if (magnitude <= knee) return radius;
  float span = maximum - knee;
  float e = exp(-2.0 * (magnitude - knee) / span);
  return sign(radius) * (knee + span * (1.0 - e) / (1.0 + e));
}
float radiusOf(Lens lens, float w) { return softClamp(lens.gain * (1.0 - lens.focus * w), lens.maximum); }

// |c| over depths [wLow, wHigh]: c is monotone in w, so the extremes are at the ends.
float2 radiusRange(float wLow, float wHigh) {
  if ((lensMaps & 1) != 0) return float2(0.0, RADIUS_BOUND);
  Lens lens = uniformLens();
  float a = radiusOf(lens, wLow), b = radiusOf(lens, wHigh);
  float low = a * b <= 0.0 ? 0.0 : min(abs(a), abs(b));
  return float2(low, max(abs(a), abs(b)));
}

#include "focus_blur_iris.hlsli"

// ---------------------------------------------------------------- source weights
float smoothUnit(float t) {
  t = saturate(t);
  return t * t * (3.0 - 2.0 * t);
}
// Share of the disc (vs the own pixel) for a level-0 source: 0 below 0.5, 1 above 1.5.
float discShare(float r) { return smoothUnit(r - 0.5); }
// C1 partition of unity over levels in log2(|c| / R_min).
float levelWeight(float r, uint level) {
  float x = log2(max(r, 1e-6) / float(minimumCells())) - float(level);
  if (level == 0 && x <= 0.0) return 1.0;
  if (level == levels && x >= 0.0) return 1.0;
  if (x <= -1.0 || x >= 1.0) return 0.0;
  return x < 0.0 ? smoothUnit(x + 1.0) : 1.0 - smoothUnit(x);
}
// Radius interval in which a level draws anything. A level weighs radius / gain, so its
// bounds scale by the gains; level 0 starts where the disc does, at radius 0.5.
float2 levelRadii(uint level) {
  float base = float(minimumCells());
  float low = level == 0 ? 0.5 : base * float(1u << level) * 0.5 * gIrisGains.x;
  float high = level >= levels ? 1e30 : base * float(1u << level) * 2.0 * gIrisGains.y;
  return float2(low, high);
}
// How much a nearer surface at wNear blocks a farther one at wFar: 0 within 1 %
// in depth (one surface, or one resting on the other), 1 beyond 3 %.
float ordering(float wNear, float wFar, bool behindAll) {
  if (behindAll) return 1.0;
  if (wNear <= 0.0) return 0.0;
  if (wFar <= 0.0) return 1.0;
  return smoothstep(ORDER_LOW, ORDER_HIGH, log2(wNear / wFar));
}

// Factor that brings a layer's summed rays to its true share. `mass` is the sum over
// the pixel before visibility; `lensCoverage` the layer's coverage over the lens. A
// layer covering the lens holds exactly 1; a partly covering one keeps its sum, which
// holds the soft shape of its edge, but never above 1. In-focus pixels sum to their
// alpha, so the factor is 1 there and they stay the input bit for bit.
float layerScale(float mass, float lensCoverage) {
  if (mass <= 0.0) return 1.0;
  float full = smoothUnit((lensCoverage - 0.97) / 0.03);
  float share = lerp(min(mass, 1.0), 1.0, full);
  return min(share / mass, 2.0);
}

// ---------------------------------------------------------------- occluder probes
// Coverage and coverage-weighted depth of `layer` around `x`, averaged under a
// tent of half-widths `footprint` pixels (per axis): one source's rays land on the
// occluder across a patch of that spacing, and tents at that spacing sum to one, so the
// sources' probes together integrate the occluder exactly at any sub-pixel phase.
// The tent's average of the cells is C1 in position and width, so a focus sweep
// moving the rays over the texel grid never kinks the visibility. The probe reads
// the pyramid level whose cells are one to two half-widths across, blended C1 with
// the next coarser level (each level alone integrates exactly, so does the blend).
float2 accumulateTap(uint layer, uint level, uint2 cell, float weight, bool depth, float2 sum) {
  float a, w = 0.0;
  if (level == 0) {
    uint i = cell.y * width + cell.x;
    a = loadLayerAlpha(layer, i);
    if (depth) w = loadLayerW(layer, i);
  } else {
    uint address = cellAddress(layer, level, cell);
    a = f16tof32(store.Load(address + 4) >> 16);
    if (depth) w = asfloat(store.Load(address + 16));
  }
  return sum + weight * float2(a, a * w);
}
// Integral of the unit tent from -infinity to s.
float tentIntegral(float s) {
  s = clamp(s, -1.0, 1.0);
  return s < 0.0 ? 0.5 * (1.0 + s) * (1.0 + s) : 1.0 - 0.5 * (1.0 - s) * (1.0 - s);
}
// Tent mass on cells first .. first + 2 for a tent centred at `centre` with
// half-width `half` (cell units, half <= 1). Measured from the first cell and
// normalised by the sum, so a narrow tent inside one cell is exactly that cell.
float3 tentWeights(float centre, float half, out int first) {
  float base = floor(centre - half);
  first = int(base);
  float c = centre - base;
  float3 weights;
  [unroll] for (int k = 0; k < 3; ++k) {
    weights[k] = max(tentIntegral((float(k + 1) - c) / half) - tentIntegral((float(k) - c) / half), 0.0);
  }
  return weights / max(weights.x + weights.y + weights.z, 1e-12);
}
float2 tentProbe(uint layer, uint level, float2 x, float2 half, bool depth) {
  uint2 size = levelSize(level);
  float span = float(1u << level);
  float2 cells = max(half / span, 1e-4);
  int2 first;
  float3 wx = tentWeights(x.x / span, cells.x, first.x);
  float3 wy = tentWeights(x.y / span, cells.y, first.y);
  float2 sum = 0.0;
  [loop] for (int j = 0; j < 3; ++j) {
    if (wy[j] <= 0.0) continue;
    [loop] for (int k = 0; k < 3; ++k) {
      if (wx[k] <= 0.0) continue;
      uint2 cell = uint2(clamp(first + int2(k, j), int2(0, 0), int2(size) - 1));
      sum = accumulateTap(layer, level, cell, wx[k] * wy[j], depth, sum);
    }
  }
  return sum;
}
float2 probe(uint layer, float2 footprint, float2 x, bool depth) {
  float2 half = max(footprint, 1e-3);
  float octave = log2(max(half.x, half.y));
  float2 result;
  if (octave < -1.0 || levels == 0) {
    result = tentProbe(layer, 0, x, half, depth);
  } else {
    // Cells of level `low` are one to two half-widths across.
    uint low = min(uint(floor(octave) + 1.0), levels);
    float t = low < levels ? smoothUnit(octave - floor(octave)) : 0.0;
    result = tentProbe(layer, low, x, half, depth);
    if (t > 0.0) result = lerp(result, tentProbe(layer, low + 1, x, half, depth), t);
  }
  return float2(result.x, result.x > 0.0 ? result.y / result.x : 0.0);
}

// Coverage and depth of `layer` over the whole lens as it lands on the layer: a disc
// of radius `radius` around `x`. A source this close to focus sees the scene through
// the entire lens, so an occluder covering that disc must block it completely. The
// cells are 1/4 to 1/2 of the radius across and stay close to the disc; a tent over
// cells wider than the footprint would read far past it and report a nearby
// silhouette as a little see-through inside the occluder. Levels blend C1 in radius.
float2 discProbeLevel(uint layer, uint level, float radius, float2 x, bool depth) {
  float span = float(1u << level);
  int2 size = int2(levelSize(level));
  int2 first = int2(floor((x - radius - 0.5 * span) / span));
  int2 last = int2(floor((x + radius + 0.5 * span) / span));
  float2 sum = 0.0;
  float total = 0.0;
  [loop] for (int j = first.y; j <= last.y; ++j) {
    [loop] for (int k = first.x; k <= last.x; ++k) {
      float2 centre = (float2(k, j) + 0.5) * span;
      float weight = smoothUnit((radius - length(centre - x)) / span + 0.5);
      if (weight <= 0.0) continue;
      uint2 cell = uint2(clamp(int2(k, j), int2(0, 0), size - 1));
      sum = accumulateTap(layer, level, cell, weight, depth, sum);
      total += weight;
    }
  }
  return total > 0.0 ? sum / total : float2(0.0, 0.0);
}
float2 discProbe(uint layer, float radius, float2 x) {
  float octave = max(log2(max(radius, 1e-3)) - 1.0, 0.0);
  uint low = min(uint(floor(octave)), levels);
  float t = low < levels ? smoothUnit(octave - floor(octave)) : 0.0;
  float2 result = discProbeLevel(layer, low, radius, x, true);
  if (t > 0.0) result = lerp(result, discProbeLevel(layer, low + 1, radius, x, true), t);
  return float2(result.x, result.x > 0.0 ? result.y / result.x : 0.0);
}

// ---------------------------------------------------------------- group state
// Per tile: radius of each layer's (continued) depth at each pixel, maxima.
groupshared float gsReduce[LAYERS][256];
// Region statistics: max alpha, min alpha, min w, max w of covered pixels.
groupshared float4 gsStatCells[8 * 32];
groupshared float4 gsRegion[8];
// One batch of compacted sources.
groupshared float4 gsPos[BATCH];    // position xy, signed radius, antialiasing width
groupshared float4 gsLight[BATCH];  // premultiplied light per unit coverage
groupshared float4 gsExtra[BATCH];  // coverage weight, source w (-1: void), cell size, iris gain
groupshared float4 gsIris[BATCH];   // iris map values at the source (only with an iris map)
groupshared uint gsScan[BATCH];


float4 statOf(uint layer, uint level, uint2 cell) {
  if (level == 0) {
    uint i = cell.y * width + cell.x;
    float a = loadLayerAlpha(layer, i);
    float w = loadLayerW(layer, i);
    return a > 0.0 ? float4(a, a, w, w) : float4(0.0, 0.0, 1e30, 0.0);
  }
  Cell c = loadCell(layer, level, cell);
  return float4(c.color.a, c.color.a, c.wMin, c.wMax);
}
// Pixel box [lo, hi) to the pyramid level where it spans at most 4 cells, and its cells.
void regionCells(float2 lo, float2 hi, out uint level, out uint2 first, out uint2 last) {
  float2 clampedLo = clamp(lo, 0.0, float2(width, height) - 1.0);
  float2 clampedHi = clamp(hi, clampedLo + 1.0, float2(width, height));
  float span = max(clampedHi.x - clampedLo.x, clampedHi.y - clampedLo.y);
  level = 0;
  while (level < levels && span / float(1u << level) > 4.0) ++level;
  float cell = float(1u << level);
  uint2 size = levelSize(level);
  first = min(uint2(clampedLo / cell), size - 1);
  last = min(uint2((clampedHi - 1e-3) / cell), size - 1);
}

// Region statistics for up to 8 queries, each a layer over the tile grown by a
// reach (gsQueryLayer / gsQueryReach, set by thread 0 before a barrier; layer
// NO_LAYER gives the neutral result), into gsRegion[query]. Group-uniform call.
static const uint NO_LAYER = 255;
groupshared uint gsQueryLayer[8];
groupshared float gsQueryReach[8];
void runQueries(uint count, float2 tileLo, float2 tileHi, uint thread) {
  GroupMemoryBarrierWithGroupSync();
  uint query = thread / 32, slot = thread % 32;
  if (query < count) {
    uint layer = gsQueryLayer[query];
    float reach = gsQueryReach[query];
    float4 stat = float4(0.0, 2.0, 1e30, 0.0);  // neutral: max, min, min, max
    if (layer != NO_LAYER) {
      uint level;
      uint2 first, last;
      regionCells(tileLo - reach, tileHi + reach, level, first, last);
      uint2 cell = first + uint2(slot % 5, slot / 5);
      if (slot < 25 && all(cell <= last)) stat = statOf(layer, level, cell);
    }
    gsStatCells[thread] = stat;
  }
  GroupMemoryBarrierWithGroupSync();
  if (thread < count) {
    float4 region = float4(0.0, 2.0, 1e30, 0.0);
    for (uint c = 0; c < 25; ++c) {
      float4 stat = gsStatCells[thread * 32 + c];
      region = float4(max(region.x, stat.x), min(region.y, stat.y), min(region.z, stat.z), max(region.w, stat.w));
    }
    gsRegion[thread] = region;
  }
  GroupMemoryBarrierWithGroupSync();
}

// ---------------------------------------------------------------- tile plan
struct Plan {
  float2 tileLo, tileHi;
  float occluderRadius[LAYERS];  // largest ray offset of each layer over the tile's pixels
  float sourceReach[SOURCES];
};
float layerMaxRadius(uint layer) {
  if (levels == 0) return RADIUS_BOUND;
  Cell top = loadCell(layer, levels, uint2(0, 0));
  if (top.wMax <= 0.0 && top.color.a <= 0.0) return 0.0;
  return radiusRange(top.wMin < 1e29 ? top.wMin : top.wMax, top.wMax).y;
}
float voidRadius() { return (lensMaps & 1) != 0 ? RADIUS_BOUND : abs(radiusOf(uniformLens(), 0.0)); }
// Largest AA half width plus balance offset of a level's cells, pixels.
float cellMargin(float span) { return 1.5 * span * gIrisGains.y + 1.0; }
float maximumCellSpan(float r) { return max(1.0, 2.0 * r / float(minimumCells())); }

// ---------------------------------------------------------------- visibility
// The ray from p through lens point u = (p - q) / c_q meets a nearer layer k at
// x_k = p - u c_k, with c_k the radius of k's depth (continued over its empty
// parts) at p. Like a source, an occluder within |c_k| < 0.5 stays in its own pixel
// and spreads C1 over [0.5, 1.5]. The layer is prefiltered over the patch of x_k
// that the source's cell represents. Thin sheets: k blocks only where it is nearer
// than the source.
static const float VISIBILITY_BLOCKED = 1.0 / 4096.0;  // well below what a pixel can show
float visibility(uint mask, uint sigmaOne, float2 pc, float4 source, float4 extra, float offsets[LAYERS]) {
  // The source's cell covers a square of lens points around u = (p - q) / c_q of
  // side S / |c_q|; neighbouring sources' squares tile the lens. Clipped to the
  // lens (as a square), its centre and width map onto each occluder.
  float2 u = (pc - source.xy) / source.z;
  float side = extra.z / abs(source.z);
  float2 lo = clamp(u - 0.5 * side, -1.0, 1.0), hi = clamp(u + 0.5 * side, -1.0, 1.0);
  float2 centre = 0.5 * (lo + hi);
  float2 width = max(hi - lo, 1e-3 * side);
  float v = 1.0;
  bool behindAll = extra.y < 0.0;
  // Nearest layer first: most rays end there, and the farther probes change nothing then.
  [loop] for (uint n = LAYERS; n-- > 0;) {
    if ((mask & (1u << n)) == 0) continue;
    float ck = offsets[n];
    float2 x = pc - centre * ck;
    bool one = (sigmaOne & (1u << n)) != 0;
    float2 hit = probe(n, width * abs(ck), x, !one);
    float sigma = one ? 1.0 : ordering(hit.y, extra.y, behindAll);
    v *= 1.0 - hit.x * sigma;
    if (v <= VISIBILITY_BLOCKED) return 0.0;
  }
  return v;
}

// Radius below which a source's rays are taken over the whole lens. Its disc holds so
// few pixels that their lens patches overlap anyway; the own pixel uses the same
// lens visibility, so nothing changes where a source's radius enters its own pixel.
static const float WHOLE_LENS_LOW = 2.0;
static const float WHOLE_LENS_HIGH = 4.0;
float wholeLensShare(float r) { return 1.0 - smoothUnit((r - WHOLE_LENS_LOW) / (WHOLE_LENS_HIGH - WHOLE_LENS_LOW)); }
// Visibility of a source at depth wq (void: behindAll) over the whole lens.
float lensVisibility(uint mask, float wq, bool behindAll, float2 hits[LAYERS]) {
  float v = 1.0;
  [unroll] for (uint k = 0; k < LAYERS; ++k) {
    if ((mask & (1u << k)) == 0) continue;
    v *= 1.0 - hits[k].x * ordering(hits[k].y, wq, behindAll);
  }
  return v;
}

#include "focus_blur_aperture.hlsli"

// ---------------------------------------------------------------- sources
// Builds the batch entry of candidate `index` of `level` for `source`; false when
// it reaches no pixel of the tile or weighs nothing.
bool sourceEntry(uint source, uint level, uint2 cell, Plan plan, out float4 pos, out float4 light, out float4 extra,
                 out float4 shape) {
  pos = 0;
  light = 0;
  extra = 0;
  shape = 0;
  uint2 size = levelSize(level);
  if (any(cell >= size)) return false;
  float span = float(1u << level);
  float2 origin = float2(cell) * span;
  float2 clipped = min(float2(span, span), float2(width, height) - origin);
  float area = clipped.x * clipped.y;
  bool isVoid = source == VOID_SOURCE;
  uint layer = isVoid ? 0 : source;
  float4 color;
  float2 position;
  float variance, w;
  if (level == 0) {
    uint i = cell.y * width + cell.x;
    color = loadLayerColor(layer, i);
    w = loadLayerW(layer, i);
    position = origin + 0.5;
    variance = 1.0 / 6.0;
  } else {
    Cell c = loadCell(layer, level, cell);
    color = c.color;
    w = c.wMean;
    position = origin + 0.5 * span + c.balance;
    variance = c.variance;
  }
  float weight;
  if (isVoid) {
    // The void is where the image shows nothing: its coverage less the background
    // layer's. An opaque render has none, so its frame edge never fades.
    float image = imageCoverage(uint2(clamp(origin + 0.5 * clipped, 0.0, float2(width, height) - 1.0)));
    weight = max(image - saturate(color.a), 0.0);
    color = 0;
    w = 0.0;
    position = origin + 0.5 * clipped;
    variance = dot(clipped, clipped) / 12.0;
  } else {
    weight = color.a;
  }
  if (weight <= 0.0) return false;
  Lens lens = lensAt(uint2(clamp(position, 0.0, float2(width, height) - 1.0)));
  float c = radiusOf(lens, w);
  float r = abs(c);
  Iris iris = gUniformIris;
  if ((lensMaps & 2) != 0) {
    shape = irisMapAt(uint2(clamp(position, 0.0, float2(width, height) - 1.0)));
    iris = gAperture ? makeApertureIris(shape.z, shape.w) : makeIris(shape.x, shape.y, shape.z, shape.w);
  }
  float gain = gIrisRound ? 1.0 : iris.gain;
  float share = levelWeight(r / gain, level) * (level == 0 ? discShare(r) : 1.0);
  if (share <= 0.0) return false;
  // The iris's edge is a smoothstep ramp in its gauge, at least aa wide along the normal.
  float ramp = max(1.0, sqrt(6.0 * max(variance, 0.0))) * gain;
  if (gAperture) ramp = min(ramp, span * gain) / APERTURE_GAIN;  // the footprint, in lens radii once over r
  // Reaches the tile when the iris's soft edge touches the tile's pixel centres; the
  // iris stays inside the unit disc, so this is the disc test at the ramp's width.
  float2 nearest = clamp(position, plan.tileLo + 0.5, plan.tileHi - 0.5);
  float limit = r + (gAperture ? APERTURE_TAIL : 0.5) * ramp;
  if (length(position - nearest) >= limit) return false;
  float mass;
  if (gIrisRound) {
    // The round edge's ramp: area pi (r^2 + aa^2 / 20).
    mass = PI * (r * r + ramp * ramp / 20.0);
  } else if (gAperture) {
    if (irisMissesTile(iris, position, plan.tileLo, plan.tileHi, sign(c), limit)) return false;
    mass = r * r * gApertureArea * iris.squeeze.x * iris.squeeze.y;
  } else {
    if (irisMissesTile(iris, position, plan.tileLo, plan.tileHi, sign(c), limit)) return false;
    mass = irisMass(iris, r, ramp);
  }
  float scale = share * area / mass;
  pos = float4(position, c, ramp);
  light = color * scale;
  extra = float4(weight * scale, isVoid ? -1.0 : w, span, gain);
  return true;
}

// Inclusive prefix sum of gsScan over the group, in a fixed order.
void scanBatch(uint thread) {
  [unroll] for (uint offset = 1; offset < BATCH; offset <<= 1) {
    // Keep the index valid when the unused branch is evaluated eagerly.
    uint previous = thread - min(thread, offset);
    uint value = gsScan[thread] + (thread >= offset ? gsScan[previous] : 0u);
    GroupMemoryBarrierWithGroupSync();
    gsScan[thread] = value;
    GroupMemoryBarrierWithGroupSync();
  }
}

// ---------------------------------------------------------------- entry
[numthreads(16, 16, 1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint3 id : SV_DispatchThreadID, uint thread : SV_GroupIndex) {
  if (thread == 0) {
    uint base = 0;
    gsLevelBase[0] = 0;
    for (uint l = 1; l <= levels + 1 && l < 32; ++l) {
      gsLevelBase[l] = base;
      if (l <= levels) {
        uint2 s = levelSize(l);
        base += s.x * s.y;
      }
    }
  }
  GroupMemoryBarrierWithGroupSync();

  bool live = id.x < width && id.y < height;
  uint2 p = min(id.xy, uint2(width, height) - 1);
  uint i = p.y * width + p.x;
  float2 pc = float2(p) + 0.5;
  Lens lens = lensAt(p);
  prepareIris();
  prepareAperture();
  const bool irisRound = gIrisRound;

  // Own pixel: every source here, the void last.
  float4 colors[LAYERS];
  float depths[LAYERS];
  float radii[LAYERS];
  [unroll] for (uint k = 0; k < LAYERS; ++k) {
    colors[k] = loadLayerColor(k, i);
    depths[k] = loadLayerW(k, i);
    radii[k] = radiusOf(lens, depths[k]);
  }
  // Ray offsets of the occluders (see visibility).
  float offsets[LAYERS];
  [unroll] for (uint k1 = 0; k1 < LAYERS; ++k1) offsets[k1] = radii[k1] * discShare(abs(radii[k1]));
  // The own-pixel share of each source (1 - b_s) converges on p through the whole
  // lens, so its visibility is the lens average: the lens disc lands on a nearer
  // layer k as a disc of radius |offset_k| around p. The straight-ray part of that
  // sum is the input pixel itself; the rest is the difference, 0 wherever the
  // occluders are in focus. Only a source near focus needs it, so it is measured on
  // first use (with the straight ray standing in until then).
  float2 lensHits[LAYERS];
  bool lensMeasured = false;
  bool nearFocus = abs(radiusOf(lens, 0.0)) < 1.5;
  [unroll] for (uint k2 = 0; k2 < LAYERS; ++k2) {
    lensHits[k2] = float2(colors[k2].a, depths[k2]);
    nearFocus = nearFocus || (abs(radii[k2]) < 1.5 && colors[k2].a > 0.0);
  }
  if (nearFocus) {
    [unroll] for (uint k5 = 0; k5 < LAYERS; ++k5) {
      if (offsets[k5] != 0.0) lensHits[k5] = discProbe(k5, abs(offsets[k5]), pc);
    }
    lensMeasured = true;
  }
  // Per source until layerScale: the own-pixel part, then the discs. The straight-ray
  // input is one colour shared by all sources, split by straightWeights.
  float4 sourceLight[SOURCES];
  float sourceCoverage[SOURCES], sourceMass[SOURCES], straightWeights[SOURCES];
  float3 sourceChannels[SOURCES];  // an artwork's per-channel coverage
  bool sourceCulled[SOURCES];
  float4 straightLight = 0.0;
  float straight = 0.0;
  {
    float shares[SOURCES], weights[SOURCES], lensWeights[SOURCES];
    float4 lights[SOURCES], lensLights[SOURCES];
    float largest = 0.0;
    [unroll] for (uint s = 0; s < SOURCES; ++s) {
      bool isVoid = s == VOID_SOURCE;
      // The void has no layer, but eagerly evaluated loads still need a valid index.
      uint layer = min(s, LAYERS - 1);
      float wq = isVoid ? 0.0 : depths[layer];
      float v = 1.0, lensV = 1.0;
      [unroll] for (uint k = 0; k < LAYERS; ++k) {
        if (!isVoid && k <= s) continue;
        v *= 1.0 - colors[k].a * ordering(depths[k], wq, isVoid);
        lensV *= 1.0 - lensHits[k].x * ordering(lensHits[k].y, wq, isVoid);
      }
      float omega = isVoid ? max(imageCoverage(p) - saturate(colors[0].a), 0.0) : colors[layer].a;
      float4 color = isVoid ? float4(0.0, 0.0, 0.0, 0.0) : colors[layer];
      weights[s] = omega * v;
      lights[s] = color * v;
      lensWeights[s] = omega * (lensV - v);
      lensLights[s] = color * (lensV - v);
      shares[s] = discShare(abs(isVoid ? radiusOf(lens, 0.0) : radii[layer]));
      sourceMass[s] = (1.0 - shares[s]) * omega;
      sourceCulled[s] = false;
      straight += weights[s];
      if (weights[s] > 0.0) largest = max(largest, shares[s]);
    }
    // sum_s (1 - b_s) C_s V_s with the straight-ray composite replaced by the input.
    straightLight = (1.0 - largest) * (beautyAt(p) * straight);
    [unroll] for (uint t = 0; t < SOURCES; ++t) {
      straightWeights[t] = (1.0 - largest) * weights[t];
      sourceLight[t] = (1.0 - shares[t]) * lensLights[t];
      sourceCoverage[t] = (1.0 - shares[t]) * lensWeights[t];
      if (weights[t] > 0.0) {
        sourceLight[t] += (largest - shares[t]) * lights[t];
        sourceCoverage[t] += (largest - shares[t]) * weights[t];
      }
      sourceChannels[t] = sourceCoverage[t].xxx;  // the own-pixel share is the same in every channel
    }
  }

  // Tile plan: occluder ray offsets over the tile's pixels.
  [unroll] for (uint k0 = 0; k0 < LAYERS; ++k0) gsReduce[k0][thread] = live ? abs(offsets[k0]) : 0.0;
  GroupMemoryBarrierWithGroupSync();
  for (uint stride = 128; stride > 0; stride >>= 1) {
    if (thread < stride) {
      [unroll] for (uint k = 0; k < LAYERS; ++k) gsReduce[k][thread] = max(gsReduce[k][thread], gsReduce[k][thread + stride]);
    }
    GroupMemoryBarrierWithGroupSync();
  }
  Plan plan;
  plan.tileLo = float2(group.xy * 16);
  plan.tileHi = min(plan.tileLo + 16.0, float2(width, height));
  [unroll] for (uint k3 = 0; k3 < LAYERS; ++k3) {
    plan.occluderRadius[k3] = gsReduce[k3][0];
    float r = layerMaxRadius(k3);
    plan.sourceReach[k3] = r + cellMargin(maximumCellSpan(r / gIrisGains.x));
  }
  {
    float r = voidRadius();
    plan.sourceReach[VOID_SOURCE] = r + cellMargin(maximumCellSpan(r / gIrisGains.x));
  }

  // Source regions: every source that can reach the tile, and its depth range.
  if (thread == 0) {
    [unroll] for (uint q = 0; q < SOURCES; ++q) {
      gsQueryLayer[q] = q == VOID_SOURCE ? 0 : q;
      gsQueryReach[q] = plan.sourceReach[q];
    }
  }
  runQueries(SOURCES, plan.tileLo, plan.tileHi, thread);
  float4 sourceRegions[SOURCES];
  [unroll] for (uint q2 = 0; q2 < SOURCES; ++q2) sourceRegions[q2] = gsRegion[q2];

  for (uint source = 0; source < SOURCES; ++source) {
    bool isVoid = source == VOID_SOURCE;
    float4 region = sourceRegions[source];
    // Nothing to draw: an empty layer. The void is skipped only when hidden.
    if (!isVoid && region.x <= 0.0) continue;
    float wLow = isVoid ? 0.0 : region.z, wHigh = isVoid ? 0.0 : region.w;
    float2 radiusBounds = isVoid ? float2(voidRadius(), voidRadius()) : radiusRange(wLow, wHigh);
    if ((lensMaps & 1) != 0) radiusBounds = float2(0.0, RADIUS_BOUND);
    if (radiusBounds.y < 0.5) continue;  // in focus: the own pixel holds all of it
    uint nearest = isVoid ? 0u : source + 1;
    for (uint level = 0; level <= levels; ++level) {
      float2 radii2 = levelRadii(level);
      if (radiusBounds.y <= radii2.x || radiusBounds.x >= radii2.y) continue;
      // Visibility plan for this level's pairs: a ray lands within |offset_k| of p
      // (lens clipped to [-1, 1] per axis) and the probe reads up to 5 half-widths
      // beyond it, a half-width being the lens patch width S / |c_q| (at most 2)
      // times |offset_k|.
      float patch = min(2.0, float(1u << level) / max(max(radiusBounds.x, radii2.x), 0.5));
      if (thread == 0) {
        [unroll] for (uint q = 0; q < LAYERS; ++q) {
          bool nearer = q >= nearest && plan.occluderRadius[q] >= 0.0;
          gsQueryLayer[q] = nearer ? q : NO_LAYER;
          gsQueryReach[q] = plan.occluderRadius[q] * (1.0 + 5.0 * patch) + 3.0;
        }
      }
      runQueries(LAYERS, plan.tileLo, plan.tileHi, thread);
      uint mask = 0, sigmaOne = 0;
      bool hidden = false;
      for (uint k = nearest; k < LAYERS; ++k) {
        float4 occ = gsRegion[k];
        if (occ.x <= 0.0) continue;
        bool one = isVoid || (wHigh > 0.0 && log2(occ.z / wHigh) >= ORDER_HIGH) || (wHigh <= 0.0 && occ.z > 0.0);
        bool zero = !isVoid && wLow > 0.0 && wLow < 1e29 && log2(occ.w / wLow) <= ORDER_LOW;
        if (zero) continue;
        mask |= 1u << k;
        if (one) sigmaOne |= 1u << k;
        if (one && occ.y >= 1.0) hidden = true;
      }
      if (hidden) {
        sourceCulled[source] = true;  // its mass is unknown; it reaches nothing here
        continue;
      }
      float span = float(1u << level);
      // Per axis: Aspect narrows the radius and the ramp, not the cell's balance offset.
      float2 reach = (min(radiusBounds.y, radii2.y) + span * gIrisGains.y) * gIrisReach + 0.5 * span + 1.0;
      float2 lo = max(plan.tileLo - reach, 0.0), hi = min(plan.tileHi + reach, float2(width, height));
      uint2 size = levelSize(level);
      uint2 first = min(uint2(lo / span), size - 1);
      uint2 last = min(uint2(max(hi - 1e-3, 0.0) / span), size - 1);
      uint2 count = last - first + 1;
      uint candidates = count.x * count.y;
      for (uint base = 0; base < candidates; base += BATCH) {
        uint index = base + thread;
        float4 pos, light, extra, shape;
        bool keep = false;
        if (index < candidates) {
          uint2 cell = first + uint2(index % count.x, index / count.x);
          keep = sourceEntry(source, level, cell, plan, pos, light, extra, shape);
        }
        gsScan[thread] = keep ? 1u : 0u;
        GroupMemoryBarrierWithGroupSync();
        scanBatch(thread);
        uint total = gsScan[BATCH - 1];
        if (keep) {
          uint slot = gsScan[thread] - 1;
          gsPos[slot] = pos;
          gsLight[slot] = light;
          gsExtra[slot] = extra;
          if ((lensMaps & 2) != 0) gsIris[slot] = shape;
        }
        GroupMemoryBarrierWithGroupSync();
        if (live) {
          for (uint e = 0; e < total; ++e) {
            float4 s = gsPos[e];
            float r = abs(s.z);
            float d = length(pc - s.xy);
            // C1 in radius and position, so a sweep never kinks where lattice
            // sources at one distance cross the edge together.
            float cover;
            float3 kernel = float3(0.0, 0.0, 0.0);
            if (irisRound) {
              cover = smoothUnit((r - d) / s.w + 0.5);
            } else if (gAperture) {
              if (d >= r + APERTURE_TAIL * s.w) {
                cover = 0.0;  // an exact end, whichever tile asks
              } else {
                Iris iris = gUniformIris;
                if ((lensMaps & 2) != 0) iris = makeApertureIris(gsIris[e].z, gsIris[e].w);
                kernel = apertureKernel(apertureLensPoint(iris, (pc - s.xy) * sign(s.z), r), s.w / r);
                cover = gApertureColor ? dot(kernel, APERTURE_LUMINANCE) : kernel.x;
              }
            } else if (d >= r + 0.5 * s.w) {
              cover = 0.0;  // d <= g: past the ramp
            } else if (d * gsExtra[e].w <= r - 0.5 * s.w) {
              cover = 1.0;  // g <= d * gain: inside the ramp
            } else {
              // Through the lens point (p - q) / c: near and far mirror.
              Iris iris = gUniformIris;
              if ((lensMaps & 2) != 0) iris = makeIris(gsIris[e].x, gsIris[e].y, gsIris[e].z, gsIris[e].w);
              cover = smoothUnit((r - irisGauge(iris, (pc - s.xy) * sign(s.z))) / s.w + 0.5);
            }
            if (cover <= 0.0) continue;
            float4 x = gsExtra[e];
            float v = 1.0;
            if (mask != 0) {
              float whole = wholeLensShare(r);
              if (whole > 0.0 && !lensMeasured) {
                [unroll] for (uint k6 = 0; k6 < LAYERS; ++k6) {
                  if (offsets[k6] != 0.0) lensHits[k6] = discProbe(k6, abs(offsets[k6]), pc);
                }
                lensMeasured = true;
              }
              float patchV = whole < 1.0 ? visibility(mask, sigmaOne, pc, s, x, offsets) : 0.0;
              float lensV = whole > 0.0 ? lensVisibility(mask, x.y, x.y < 0.0, lensHits) : 0.0;
              v = lerp(patchV, lensV, whole);
            }
            float k3 = cover * v;
            sourceMass[source] += x.x * cover;
            if (gAperture && gApertureColor) {
              // Per channel: light and its own coverage through the channel's kernel.
              sourceLight[source] += float4(gsLight[e].rgb * kernel * v, gsLight[e].a * k3);
              sourceChannels[source] += x.x * kernel * v;
            } else {
              sourceLight[source] += gsLight[e] * k3;
            }
            sourceCoverage[source] += x.x * k3;
          }
        }
        GroupMemoryBarrierWithGroupSync();
      }
    }
  }
  if (!live) return;
  if (imageCoverage(p) <= 0.0) {
    writeOutput(p, beautyAt(p));  // outside the depth Image
    return;
  }
  float4 sum = 0.0;
  float coverage = 0.0, straightShare = 0.0;
  float3 channels = float3(0.0, 0.0, 0.0);
  [unroll] for (uint f = 0; f < SOURCES; ++f) {
    float scale = 1.0;
    if (f != VOID_SOURCE && !sourceCulled[f] && sourceMass[f] > 0.0) {
      // The layer's own coverage over its lens footprint at this pixel.
      float selfCoverage = offsets[f] != 0.0 ? probe(f, 1.2247449 * abs(offsets[f]).xx, pc, false).x : colors[f].a;
      scale = layerScale(sourceMass[f], selfCoverage);
    }
    sum += scale * sourceLight[f];
    coverage += scale * (sourceCoverage[f] + straightWeights[f]);
    channels += scale * (sourceChannels[f] + straightWeights[f]);
    straightShare += scale * straightWeights[f];
  }
  float straightTotal = 0.0;
  [unroll] for (uint g = 0; g < SOURCES; ++g) straightTotal += straightWeights[g];
  if (straightTotal > 0.0) sum += straightLight * (straightShare / straightTotal);
  if (gAperture && gApertureColor) {
    float3 rgb = float3(channels.r > 0.0 ? sum.r / channels.r : 0.0, channels.g > 0.0 ? sum.g / channels.g : 0.0,
                        channels.b > 0.0 ? sum.b / channels.b : 0.0);
    writeOutput(p, float4(rgb, coverage > 0.0 ? sum.a / coverage : 0.0));
    return;
  }
  writeOutput(p, coverage > 0.0 ? sum / coverage : 0.0);
}
