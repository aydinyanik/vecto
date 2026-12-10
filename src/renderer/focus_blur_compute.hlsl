// Focus Blur (DOF-R1): the lens-independent layered scene (P0) and its views.
//
// Binding 0 is the job buffer: the beauty input at offset 0, the depth render,
// optional F32 lens maps, the output image and per-job scratch (push-pull
// moments, layer cut tables, per-pixel samples). Binding 1 is the persistent
// store that keeps P0 between frames: the inputs it was built from, the two
// fragments per pixel, three filled layers and their pyramids.
//
// No decision here reads a lens parameter: P0 depends on the image and depth
// only. A job first compares its inputs with the stored copies; the rebuild
// passes then dispatch indirectly and launch no groups when nothing changed.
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
  // Bit 0: lens maps A and B. Bit 1: iris map. Bits 8 to 15: Blades.
  uint lensMaps;
  float bladeCurvature, irisRotation, irisAspect;
  float focusDistance, fStop, focalLength, sensorWidth;
  float blurScale, maximumBlur, unitMillimeters, imageWidthPixels;
};
#ifdef VECTO_SPIRV
[[vk::binding(0, 0)]]
#endif
globallycoherent RWByteAddressBuffer storage : register(u0);
#ifdef VECTO_SPIRV
[[vk::binding(1, 0)]]
#endif
globallycoherent RWByteAddressBuffer store : register(u1);

// ---------------------------------------------------------------- constants
static const uint NONE = 0xffffffff;
static const uint MAGIC = 0x46424c32;  // "FBL2"
// Store header.
static const uint HEADER_MAGIC = 0, HEADER_WIDTH = 4, HEADER_HEIGHT = 8, HEADER_CHANGED = 12;
static const uint prevOffset = 4096;  // Right after the header: kHeaderBytes in focus_blur_compute.cpp.
static const uint SLOT_BASE = 16;  // uint3 indirect group counts, 16 bytes apart
static const uint SLOT_TILES = 0, SLOT_ONE = 1, SLOT_ROWS = 2, SLOT_COLS = 3, SLOT_LEVEL = 4;
static const uint STATS = 512;  // statistics block
static const uint STAT_DEPTH_WIDTHS = STATS;          // 16 uints
static const uint STAT_COLOR_WIDTHS = STATS + 64;     // 16 uints
static const uint STAT_Z_ERROR = STATS + 128;         // fixed-point sums
static const uint STAT_W_ERROR = STATS + 132;
static const uint STAT_MIXED = STATS + 136;
static const uint STAT_SAMPLES = STATS + 140;
static const uint STAT_RADIUS = STATS + 144;          // search window radius (1..4)
static const uint STAT_CONVENTION = STATS + 148;      // 0 z-mixed, 1 w-mixed, 2 aliased
static const uint STAT_DEPTH_WIDTH = STATS + 152;     // measured depth transition width
static const uint STAT_COLOR_WIDTH = STATS + 156;     // measured colour transition width
static const uint STATS_END = STATS + 160;
static const uint CONVENTION_Z = 0, CONVENTION_W = 1, CONVENTION_ALIASED = 2;

// Steps (phase & 255); the level/layer index rides in bits 8..15 and 16..23.
static const uint STEP_COMPARE = 1, STEP_ARM = 2, STEP_INGEST = 3, STEP_ROWS = 4, STEP_COLS = 5;
static const uint STEP_STATS = 6, STEP_UNMIX = 7, STEP_PUSH = 8, STEP_PULL = 9;
static const uint STEP_CUT_CLEAR = 10, STEP_CUT_RANGE = 11, STEP_CUT_COUNT = 12, STEP_CUT_SOLVE = 13;
static const uint STEP_ASSIGN_LAYERS = 14, STEP_FILL_SAMPLE = 15, STEP_LAYER_RESOLVE = 16;
static const uint STEP_LAYER_PYRAMID = 17, STEP_FINISH = 18, STEP_VIEW = 19;

// Views.
static const uint VIEW_RESULT = 0, VIEW_FOCUS = 1, VIEW_LAYERS = 2, VIEW_LAYER0 = 3;

// Fragment flags.
static const uint FRAG_EDGE = 1;       // inside an edge window (two surfaces)
static const uint FRAG_PURE_F = 2;     // the pixel is the nearer surface only
static const uint FRAG_PURE_B = 4;     // the pixel is the farther surface only
static const uint FRAG_MIXED = 8;      // the pixel mixes both
static const uint FRAG_VALID = 16;     // depth is known
static const uint FRAG_SEED1 = 32;     // front side of an occlusion edge
static const uint FRAG_BAND = 128;     // inside the colour transition band of an edge
static const uint FRAG_FRONT_SHIFT = 8;   // 3 bits: front fragment layer
static const uint FRAG_BACK_SHIFT = 11;   // 3 bits: back fragment layer
// Layers 0 .. TOP_LAYER, farthest first: see "layers by depth".
static const uint LAYER_COUNT = 3;
static const uint TOP_LAYER = LAYER_COUNT - 1;

// Thresholds on depth ratios (log2 w units) and colour; never on the lens.
static const float EDGE_RATIO_LOW = 0.0144;   // log2(1.01)
static const float EDGE_RATIO_HIGH = 0.0426;  // log2(1.03)
static const float RIDGE = 1e-4;
static const float MATTE_MISFIT_LOW = 0.25, MATTE_MISFIT_HIGH = 0.75;  // of the distance between the two colours

// Layouts.
static const uint FRAG_BYTES = 24;    // C_B (4 x f16), alpha_F | flags, w_F, w_B, spare
static const uint LAYER_BYTES = 12;   // premultiplied colour (4 x f16), w
static const uint CELL_BYTES = 32;    // pyramid cell
static const uint MOMENT_FLOATS = 13; // plane moments (9) + colour sums (4)

uint step() { return phase & 255; }
uint stepLevel() { return (phase >> 8) & 255; }
uint stepLayer() { return (phase >> 16) & 255; }
uint pixelCount() { return width * height; }

// ---------------------------------------------------------------- image access
float4 unpackHalf4(uint2 bits) {
  return float4(f16tof32(bits.x), f16tof32(bits.x >> 16), f16tof32(bits.y), f16tof32(bits.y >> 16));
}
uint2 packHalf4(float4 value) {
  uint4 h = f32tof16(value);
  return uint2(h.x | (h.y << 16), h.z | (h.w << 16));
}
uint imageRow(uint y, uint bottomUp) { return bottomUp != 0 ? height - 1 - y : y; }
float4 beautyAt(uint2 p) { return unpackHalf4(storage.Load2(imageRow(p.y, inputBottomUp) * pitch + p.x * 8)); }
float4 depthRenderAt(uint2 p) {
  return unpackHalf4(storage.Load2(depthOffset + imageRow(p.y, depthBottomUp) * pitch + p.x * 8));
}
void writeOutput(uint2 p, float4 value) { storage.Store2(outputOffset + p.y * pitch + p.x * 8, packHalf4(value)); }

// Depth: the drawn depth image is premultiplied by its coverage, so dividing it
// out recovers the depth of a partly covered pixel (the raster's last row and
// column) exactly. Only coverage too thin for F16 to divide out has no depth.
bool depthOf(float4 render, out float z) {
  z = render.a > 1.0 / 64.0 ? render.r / render.a : 0.0;
  return z > 0.0;
}
// How fully a pixel shows its surfaces, the divisor that brings its colours to full
// coverage. With depth it is the image's coverage of the pixel (1 inside the image,
// less only on the raster's last row and column, where beauty and depth are scaled
// alike), or the beauty's alpha where that is larger, so an opaque pixel is never
// brightened. Without depth a pixel counts fully when it is mostly opaque.
float pixelCoverage(uint2 p) {
  float4 depth = depthRenderAt(p);
  float alpha = saturate(beautyAt(p).a);
  float z;
  if (!depthOf(depth, z)) return alpha >= 0.5 ? 1.0 : 0.0;
  return max(saturate(depth.a), alpha);
}
float wOf(float z) { return z > 0.0 ? 1.0 / z : 0.0; }
float luminance(float4 c) { return dot(c.rgb, float3(0.2126, 0.7152, 0.0722)); }
bool inside(int2 p) { return p.x >= 0 && p.y >= 0 && p.x < int(width) && p.y < int(height); }
uint indexOf(uint2 p) { return p.y * width + p.x; }

// ---------------------------------------------------------------- store records
uint prevBeautyAddress(uint i) { return prevOffset + i * 8; }
uint prevDepthAddress(uint i) { return prevOffset + pixelCount() * 8 + i * 4; }

struct Fragment {
  float4 back;     // C_B, premultiplied
  float alphaF;    // coverage of the nearer surface
  uint flags;
  float wF, wB;
};
uint fragAddress(uint i) { return fragOffset + i * FRAG_BYTES; }
Fragment loadFragment(uint i) {
  uint a = fragAddress(i);
  uint4 head = store.Load4(a);
  uint2 tail = store.Load2(a + 16);
  Fragment f;
  f.back = unpackHalf4(head.xy);
  f.alphaF = f16tof32(head.z);
  f.flags = head.z >> 16;
  f.wF = asfloat(head.w);
  f.wB = asfloat(tail.x);
  return f;
}
void storeFragment(uint i, Fragment f) {
  uint a = fragAddress(i);
  uint2 back = packHalf4(f.back);
  store.Store4(a, uint4(back.x, back.y, f32tof16(f.alphaF) | (f.flags << 16), asuint(f.wF)));
  store.Store(a + 16, asuint(f.wB));
}
uint frontLayer(uint flags) { return (flags >> FRAG_FRONT_SHIFT) & 7; }
uint backLayer(uint flags) { return (flags >> FRAG_BACK_SHIFT) & 7; }

uint layerAddress(uint layer, uint i) { return layerOffset + (layer * pixelCount() + i) * LAYER_BYTES; }
void storeLayer(uint layer, uint i, float4 color, float w) {
  uint2 c = packHalf4(color);
  store.Store3(layerAddress(layer, i), uint3(c.x, c.y, asuint(w)));
}
float4 loadLayerColor(uint layer, uint i) { return unpackHalf4(store.Load2(layerAddress(layer, i))); }
float loadLayerW(uint layer, uint i) { return asfloat(store.Load(layerAddress(layer, i) + 8)); }

// Pyramid geometry: level l >= 1 has ceil(width / 2^l) x ceil(height / 2^l) cells.
uint2 levelSize(uint level) {
  return uint2(max(1u, (width + (1u << level) - 1) >> level), max(1u, (height + (1u << level) - 1) >> level));
}
uint levelBase(uint level) {
  uint base = 0;
  for (uint l = 1; l < level; ++l) {
    uint2 s = levelSize(l);
    base += s.x * s.y;
  }
  return base;
}
uint pyramidCells() { return levelBase(levels + 1); }

// ---------------------------------------------------------------- fixed-point stats
// Sums of values in [0, 1] at 1/256 resolution: integer adds keep frames reproducible.
void addStat(uint address, float value) { store.InterlockedAdd(address, uint(saturate(value) * 256.0 + 0.5)); }
float statValue(uint address) { return float(store.Load(address)) / 256.0; }

// ---------------------------------------------------------------- compare and arm
// Any difference to the stored inputs (or a store built for another size) marks
// P0 stale. Bits are compared exactly: identical renders keep P0.
void compareInputs(uint2 p) {
  uint i = indexOf(p);
  if (i == 0) {
    bool same = store.Load(HEADER_MAGIC) == MAGIC && store.Load(HEADER_WIDTH) == width && store.Load(HEADER_HEIGHT) == height;
    if (!same) store.InterlockedOr(HEADER_CHANGED, 1u);
  }
  uint2 beauty = storage.Load2(imageRow(p.y, inputBottomUp) * pitch + p.x * 8);
  uint2 depth = storage.Load2(depthOffset + imageRow(p.y, depthBottomUp) * pitch + p.x * 8);
  // Depth keeps its red (value) and alpha (coverage) halves.
  uint depthBits = (depth.x & 0xffff) | (depth.y & 0xffff0000);
  if (any(store.Load2(prevBeautyAddress(i)) != beauty) || store.Load(prevDepthAddress(i)) != depthBits)
    store.InterlockedOr(HEADER_CHANGED, 1u);
}

void writeSlot(uint slot, uint3 groups) { store.Store3(SLOT_BASE + slot * 16, groups); }

void arm() {
  bool changed = store.Load(HEADER_CHANGED) != 0 || store.Load(HEADER_MAGIC) != MAGIC;
  store.Store(HEADER_CHANGED, 0);
  uint3 none = uint3(0, 0, 0);
  writeSlot(SLOT_TILES, changed ? uint3((width + 15) / 16, (height + 15) / 16, 1) : none);
  writeSlot(SLOT_ONE, changed ? uint3(1, 1, 1) : none);
  writeSlot(SLOT_ROWS, changed ? uint3((height + 63) / 64, 1, 1) : none);
  writeSlot(SLOT_COLS, changed ? uint3((width + 63) / 64, 1, 1) : none);
  for (uint level = 1; level <= levels; ++level) {
    uint2 s = levelSize(level);
    writeSlot(SLOT_LEVEL + level - 1, changed ? uint3((s.x + 15) / 16, (s.y + 15) / 16, 1) : none);
  }
  if (changed) {
    store.Store(HEADER_MAGIC, 0);
    for (uint a = STATS; a < STATS_END; a += 4) store.Store(a, 0);
  }
}

void ingest(uint2 p) {
  uint i = indexOf(p);
  uint2 beauty = storage.Load2(imageRow(p.y, inputBottomUp) * pitch + p.x * 8);
  uint2 depth = storage.Load2(depthOffset + imageRow(p.y, depthBottomUp) * pitch + p.x * 8);
  store.Store2(prevBeautyAddress(i), beauty);
  store.Store(prevDepthAddress(i), (depth.x & 0xffff) | (depth.y & 0xffff0000));
}

void finish() {
  store.Store(HEADER_WIDTH, width);
  store.Store(HEADER_HEIGHT, height);
  store.Store(HEADER_MAGIC, MAGIC);
}

// ---------------------------------------------------------------- transition widths
// One thread scans a row (or column). A depth transition is a run of steps of
// more than 0.1 % that together change depth by at least 3 % within 8 pixels;
// longer runs are slopes. Its colour band extends while colour keeps changing,
// which includes the rings of negative-lobe pixel filters.
float scanLw(uint2 p, out bool valid) {
  float z;
  valid = depthOf(depthRenderAt(p), z);
  return valid ? log2(wOf(z)) : 0.0;
}
float colorStep(float4 a, float4 b) {
  float4 d = abs(a - b);
  return max(max(d.r, d.g), max(d.b, d.a));
}
void scanLine(uint lineIndex, bool rows) {
  uint extent = rows ? width : height;
  if (lineIndex >= (rows ? height : width)) return;
  uint2 axis = rows ? uint2(1, 0) : uint2(0, 1);
  uint2 origin = rows ? uint2(0, lineIndex) : uint2(lineIndex, 0);
  const float stepRatio = 0.00144;  // log2(1.001)
  uint x = 0;
  while (x + 1 < extent) {
    bool validA, validB;
    float a = scanLw(origin + axis * x, validA);
    float b = scanLw(origin + axis * (x + 1), validB);
    if (!validA || !validB || abs(b - a) <= stepRatio) { ++x; continue; }
    // Follow the run in one direction of change.
    float direction = sign(b - a);
    uint end = x + 1;
    float last = b;
    while (end + 1 < extent && end - x < 9) {
      bool validNext;
      float next = scanLw(origin + axis * (end + 1), validNext);
      if (!validNext || (next - last) * direction <= stepRatio) break;
      last = next;
      ++end;
    }
    uint steps = end - x;
    float total = abs(last - a);
    if (steps <= 8 && total >= EDGE_RATIO_HIGH) {
      store.InterlockedAdd(STAT_DEPTH_WIDTHS + 4 * min(steps, 15u), 1u);
      store.InterlockedAdd(STAT_SAMPLES, 1u);
      if (steps >= 2) store.InterlockedAdd(STAT_MIXED, 1u);
      // Colour band around the depth run.
      float4 colorA = beautyAt(origin + axis * x), colorB = beautyAt(origin + axis * end);
      float threshold = 0.02 * colorStep(colorA, colorB) + 1e-4;
      uint left = x, right = end;
      while (left > 0 && x - left < 8 &&
             colorStep(beautyAt(origin + axis * left), beautyAt(origin + axis * (left - 1))) > threshold) --left;
      while (right + 1 < extent && right - end < 8 &&
             colorStep(beautyAt(origin + axis * right), beautyAt(origin + axis * (right + 1))) > threshold) ++right;
      store.InterlockedAdd(STAT_COLOR_WIDTHS + 4 * min(right - left, 15u), 1u);
      // One intermediate pixel: compare its colour share with z and 1/z mixing.
      if (steps == 2) {
        float4 colorM = beautyAt(origin + axis * (x + 1));
        bool aNear = direction < 0;  // larger log w is nearer
        float4 nearC = aNear ? colorA : colorB, farC = aNear ? colorB : colorA;
        float4 span = nearC - farC;
        float contrast = dot(span, span);
        if (contrast > 0.0025) {
          float alphaColor = dot(colorM - farC, span) / contrast;
          float wA = exp2(a), wM = exp2(scanLw(origin + axis * (x + 1), validB)), wB = exp2(last);
          float wNear = aNear ? wA : wB, wFar = aNear ? wB : wA;
          float tW = (wM - wFar) / (wNear - wFar);
          float tZ = (1.0 / wFar - 1.0 / wM) / (1.0 / wFar - 1.0 / wNear);
          if (alphaColor > 0.1 && alphaColor < 0.9) {
            addStat(STAT_Z_ERROR, (alphaColor - tZ) * (alphaColor - tZ));
            addStat(STAT_W_ERROR, (alphaColor - tW) * (alphaColor - tW));
          }
        }
      }
    }
    x = end;
  }
}

uint percentile(uint base, float fraction) {
  uint total = 0;
  for (uint b = 0; b < 16; ++b) total += store.Load(base + 4 * b);
  if (total == 0) return 0;
  uint target = uint(ceil(fraction * float(total))), running = 0;
  for (uint b = 0; b < 16; ++b) {
    running += store.Load(base + 4 * b);
    if (running >= target) return b;
  }
  return 15;
}

void stats() {
  uint depthWidth = percentile(STAT_DEPTH_WIDTHS, 0.75);
  uint colorWidth = max(percentile(STAT_COLOR_WIDTHS, 0.75), depthWidth);
  store.Store(STAT_DEPTH_WIDTH, depthWidth);
  store.Store(STAT_COLOR_WIDTH, colorWidth);
  // The window must hold pure samples on both sides of the colour band.
  uint radius = store.Load(STAT_SAMPLES) == 0 ? 2u : clamp((colorWidth + 1) / 2 + 1, 1u, 4u);
  store.Store(STAT_RADIUS, radius);
  uint samples = store.Load(STAT_SAMPLES), mixed = store.Load(STAT_MIXED);
  uint convention = CONVENTION_Z;
  if (samples > 0 && mixed * 10 < samples) convention = CONVENTION_ALIASED;
  else if (statValue(STAT_W_ERROR) < statValue(STAT_Z_ERROR)) convention = CONVENTION_W;
  store.Store(STAT_CONVENTION, convention);
}

#include "focus_blur_unmix.hlsli"

// ---------------------------------------------------------------- per-pixel samples
// Scratch record per pixel: colour, depth w, depth weight, colour weight, misc bits.
static const uint SAMPLE_BYTES = 32;
// Layer fill: the sample keeps its exact value; it is a known-empty sample of a nearer layer.
static const uint MISC_KNOWN = 4, MISC_EMPTY = 8;
uint sampleAddress(uint i) { return sampleOffset + i * SAMPLE_BYTES; }
void storeSample(uint i, float4 color, float w, float depthWeight, float colorWeight) {
  uint a = sampleAddress(i);
  storage.Store4(a, asuint(color));
  storage.Store3(a + 16, uint3(asuint(w), asuint(depthWeight), asuint(colorWeight)));
}
float4 sampleColor(uint i) { return asfloat(storage.Load4(sampleAddress(i))); }
float3 sampleDepth(uint i) { return asfloat(storage.Load3(sampleAddress(i) + 16)); }  // w, depth weight, colour weight
uint sampleMisc(uint i) { return storage.Load(sampleAddress(i) + 28); }
void storeSampleMisc(uint i, uint misc) { storage.Store(sampleAddress(i) + 28, misc); }

// ---------------------------------------------------------------- push-pull moments
// Depth moments of a weighted plane fit in normalized image coordinates, and
// weighted colour sums with their own weight, so empty-layer samples never bend
// the depth plane: a = (s0, su, sv, suu), b = (suv, svv, sw, suw), e = (svw, wc).
struct Moments {
  float4 a;
  float4 b;
  float4 color;
  float2 e;
};
static const uint MOMENT_BYTES = 56;
float2 normalizedPosition(float2 pixel) {
  float scale = 1.0 / float(max(width, height));
  return (pixel - 0.5 * float2(width, height)) * scale;
}
Moments emptyMoments() {
  Moments m;
  m.a = 0;
  m.b = 0;
  m.color = 0;
  m.e = 0;
  return m;
}
Moments sampleMoments(uint2 p) {
  uint i = indexOf(p);
  float4 color = sampleColor(i);
  float3 depth = sampleDepth(i);
  float2 uv = normalizedPosition(float2(p) + 0.5);
  float w = depth.x, wd = depth.y, wc = depth.z;
  Moments m;
  m.a = wd * float4(1, uv.x, uv.y, uv.x * uv.x);
  m.b = wd * float4(uv.x * uv.y, uv.y * uv.y, w, uv.x * w);
  // A surface sample weighs by its pixel's coverage, so the mean is the surface
  // colour at full coverage however thinly the image covers a pixel (the raster's
  // last row and column). A known-empty sample of a nearer layer weighs fully and
  // pulls the fill toward empty.
  float cover = (sampleMisc(i) & MISC_EMPTY) != 0 ? 1.0 : pixelCoverage(p);
  m.color = cover > 0.0 ? wc * color : 0.0;
  m.e = float2(wd * uv.y * w, wc * cover);
  return m;
}
Moments addMoments(Moments x, Moments y) {
  x.a += y.a;
  x.b += y.b;
  x.color += y.color;
  x.e += y.e;
  return x;
}
Moments scaledMoments(Moments m, float depthScale, float colorScale) {
  m.a *= depthScale;
  m.b *= depthScale;
  m.e.x *= depthScale;
  m.color *= colorScale;
  m.e.y *= colorScale;
  return m;
}
uint momentAddress(uint level, uint2 cell) {
  return momentOffset + (levelBase(level) + cell.y * levelSize(level).x + cell.x) * MOMENT_BYTES;
}
Moments loadMoments(uint level, uint2 cell) {
  uint address = momentAddress(level, cell);
  Moments m;
  m.a = asfloat(storage.Load4(address));
  m.b = asfloat(storage.Load4(address + 16));
  m.color = asfloat(storage.Load4(address + 32));
  m.e = asfloat(storage.Load2(address + 48));
  return m;
}
void storeMoments(uint level, uint2 cell, Moments m) {
  uint address = momentAddress(level, cell);
  storage.Store4(address, asuint(m.a));
  storage.Store4(address + 16, asuint(m.b));
  storage.Store4(address + 32, asuint(m.color));
  storage.Store2(address + 48, asuint(m.e));
}
// The coarser level at a child cell: its four nearest parent cells, each
// normalized to unit depth and colour weight, blended bilinearly so the fill is
// continuous across parent cells. Depth and colour renormalize over the parents
// that hold data of their kind.
Moments parentEstimate(uint parentLevel, uint2 child) {
  uint2 size = levelSize(parentLevel);
  float2 at = (float2(child) + 0.5) * 0.5 - 0.5;
  int2 base = int2(floor(at));
  float2 t = at - float2(base);
  Moments depthSum = emptyMoments(), colorSum = emptyMoments();
  float depthWeight = 0, colorWeight = 0;
  for (uint k = 0; k < 4; ++k) {
    int2 offset = int2(k & 1, k >> 1);
    int2 cell = clamp(base + offset, int2(0, 0), int2(size) - 1);
    float weight = (offset.x != 0 ? t.x : 1.0 - t.x) * (offset.y != 0 ? t.y : 1.0 - t.y);
    if (weight <= 0.0) continue;
    Moments m = loadMoments(parentLevel, uint2(cell));
    if (m.a.x > 0.0) {
      depthSum = addMoments(depthSum, scaledMoments(m, weight / m.a.x, 0.0));
      depthWeight += weight;
    }
    if (m.e.y > 0.0) {
      colorSum = addMoments(colorSum, scaledMoments(m, 0.0, weight / m.e.y));
      colorWeight += weight;
    }
  }
  Moments result = emptyMoments();
  if (depthWeight > 0.0) result = addMoments(result, scaledMoments(depthSum, 1.0 / depthWeight, 0.0));
  if (colorWeight > 0.0) result = addMoments(result, scaledMoments(colorSum, 0.0, 1.0 / colorWeight));
  return result;
}
// Adds the coarser estimate for the share of unit weight the child lacks.
Moments pullMoments(Moments child, Moments estimate) {
  return addMoments(child, scaledMoments(estimate, max(0.0, 1.0 - child.a.x), max(0.0, 1.0 - child.e.y)));
}
float4 momentColor(Moments m) { return m.e.y > 0.0 ? m.color / m.e.y : 0.0; }
// The weighted least-squares plane in w = 1/z, evaluated at `uv`. A plane in
// camera space is affine in w, so a tilted table continues as the same plane.
float planeAt(Moments m, float2 uv) {
  float s0 = m.a.x;
  if (s0 <= 0.0) return 0.0;
  float mu = m.a.y / s0, mv = m.a.z / s0, mw = m.b.z / s0;
  float cuu = m.a.w / s0 - mu * mu, cuv = m.b.x / s0 - mu * mv, cvv = m.b.y / s0 - mv * mv;
  float cuw = m.b.w / s0 - mu * mw, cvw = m.e.x / s0 - mv * mw;
  float ridge = 1e-3 * (cuu + cvv) + 1e-12;
  float det = (cuu + ridge) * (cvv + ridge) - cuv * cuv;
  if (det <= 0.0) return mw;
  float gu = ((cvv + ridge) * cuw - cuv * cvw) / det;
  float gv = ((cuu + ridge) * cvw - cuv * cuw) / det;
  float w = mw + gu * (uv.x - mu) + gv * (uv.y - mv);
  return clamp(w, 0.5 * mw, 2.0 * mw);
}

void push(uint2 cell) {
  uint level = stepLevel();
  uint2 size = levelSize(level);
  if (any(cell >= size)) return;
  Moments sum = emptyMoments();
  for (uint k = 0; k < 4; ++k) {
    uint2 child = cell * 2 + uint2(k & 1, k >> 1);
    if (level == 1) {
      if (child.x < width && child.y < height) sum = addMoments(sum, sampleMoments(child));
    } else {
      uint2 childSize = levelSize(level - 1);
      if (child.x < childSize.x && child.y < childSize.y) sum = addMoments(sum, loadMoments(level - 1, child));
    }
  }
  storeMoments(level, cell, sum);
}
void pull(uint2 cell) {
  uint level = stepLevel();
  if (level >= levels || any(cell >= levelSize(level))) return;
  storeMoments(level, cell, pullMoments(loadMoments(level, cell), parentEstimate(level + 1, cell)));
}
// Level 0: the pixel's own sample plus what the level-1 cells supply.
Moments resolvedMoments(uint2 p) {
  Moments own = sampleMoments(p);
  return levels >= 1 ? pullMoments(own, parentEstimate(1, p)) : own;
}

// ---------------------------------------------------------------- layers by depth
// A pixel's layer is a function of its depth alone: nearer is never on a lower layer.
// A surface therefore cannot rise above what it rests on (a contact shadow stays with
// the depth it has), occlusion can form no cycles, and surfaces meeting with continuous
// depth at a contact need no edge between them.
//
// Same-layer surfaces do not occlude each other in the gather, so the cuts go where they
// separate the most occlusion edges. Each edge pixel adds its depth interval (far bin,
// near bin) to a table, and a cut stabs every interval it falls inside. The cuts that
// stab the most intervals come from an exact dynamic program over the sorted cuts: with
// s the previous cut, cut t newly stabs the intervals that start in [s, t) and reach t.
// Equal totals take the cut slicing the least continuous surface. A cut stabbing too few new
// edges would only slice surfaces, so it is dropped and the top layers stay empty. Decisions read the image and depth only, never the lens. Atomic
// adds commute and the solve runs serially with a fixed tie-break: frames are reproducible.
static const uint CUT_BINS = 128;
static const uint CUT_COUNT = LAYER_COUNT - 1;
static const float CUT_SPAN_OCTAVES = 10.0;  // nearer depths keep their resolution next to a sky at infinity
static const float CUT_MIN_SPAN = 1e-3;      // a flatter image has nothing to separate
static const float CUT_SEAM_COST = 1e-4;     // in edges; only breaks ties. Paying a real price drops the cuts between
                                             // touching fruit, and same-layer surfaces do not occlude each other.
static const uint CUT_RANGE_MIN = 0, CUT_RANGE_MAX = 4, CUT_VALUES = 8;
static const uint CUT_EDGES = 64;
static const uint CUT_PREFIX = CUT_EDGES + CUT_BINS * CUT_BINS * 4;
static const uint CUT_BEST = CUT_PREFIX + (CUT_BINS + 1) * (CUT_BINS + 1) * 4;
static const uint CUT_FROM = CUT_BEST + CUT_COUNT * CUT_BINS * 4;
static const uint CUT_PIXELS = CUT_FROM + CUT_COUNT * CUT_BINS * 4;
uint cutEdgeAddress(uint back, uint front) { return cutOffset + CUT_EDGES + (back * CUT_BINS + front) * 4; }
// Sum of the edges with far bin < a and near bin >= b.
uint cutPrefixAddress(uint a, uint b) { return cutOffset + CUT_PREFIX + (a * (CUT_BINS + 1) + b) * 4; }
uint cutBestAddress(uint k, uint t) { return cutOffset + CUT_BEST + (k * CUT_BINS + t) * 4; }
uint cutFromAddress(uint k, uint t) { return cutOffset + CUT_FROM + (k * CUT_BINS + t) * 4; }
uint cutSeamAddress(uint bin) { return cutOffset + CUT_PIXELS + bin * 4; }
uint encodeLogW(float w) { return uint((clamp(log2(w), -64.0, 63.0) + 64.0) * 16777216.0); }
float decodeLogW(uint e) { return float(e) / 16777216.0 - 64.0; }
void cutClear() {
  for (uint i = 0; i < CUT_BINS * CUT_BINS; ++i) storage.Store(cutOffset + CUT_EDGES + i * 4, 0);
  for (uint bin = 0; bin < CUT_BINS; ++bin) storage.Store(cutSeamAddress(bin), 0);
  storage.Store(cutOffset + CUT_RANGE_MIN, NONE);
  storage.Store(cutOffset + CUT_RANGE_MAX, 0);
}
void cutRange(uint2 p) {
  Fragment f = loadFragment(indexOf(p));
  if ((f.flags & FRAG_VALID) == 0 || f.wF <= 0.0) return;
  float far = (f.flags & FRAG_MIXED) != 0 && f.wB > 0.0 ? min(f.wF, f.wB) : f.wF;
  float near = max(f.wF, far);
  storage.InterlockedMin(cutOffset + CUT_RANGE_MIN, encodeLogW(far));
  storage.InterlockedMax(cutOffset + CUT_RANGE_MAX, encodeLogW(near));
}
float2 cutRangeLog() {
  float high = decodeLogW(storage.Load(cutOffset + CUT_RANGE_MAX));
  float low = decodeLogW(storage.Load(cutOffset + CUT_RANGE_MIN));
  return float2(max(low, high - CUT_SPAN_OCTAVES), high);
}
void cutCount(uint2 p) {
  Fragment f = loadFragment(indexOf(p));
  if ((f.flags & FRAG_VALID) == 0 || f.wF <= 0.0) return;
  float2 range = cutRangeLog();
  if (range.y - range.x < CUT_MIN_SPAN) return;
  float scale = float(CUT_BINS) / (range.y - range.x);
  float here = log2(f.wF);
  uint front = uint(clamp((here - range.x) * scale, 0.0, float(CUT_BINS - 1)));
  // A neighbour on the same continuous surface: the cuts between the two bins slice it.
  // Each pair adds to a difference array over the bins; cutSolve integrates it.
  static const int2 FORWARD[2] = { int2(1, 0), int2(0, 1) };
  for (uint k = 0; k < 2; ++k) {
    int2 q = int2(p) + FORWARD[k];
    if (!inside(q)) continue;
    Fragment g = loadFragment(indexOf(uint2(q)));
    if ((g.flags & FRAG_VALID) == 0 || g.wF <= 0.0) continue;
    float there = log2(g.wF);
    if (abs(there - here) >= EDGE_RATIO_HIGH) continue;
    uint other = uint(clamp((there - range.x) * scale, 0.0, float(CUT_BINS - 1)));
    if (other == front) continue;
    uint firstCut = min(front, other) + 1, pastLast = max(front, other) + 1;
    storage.InterlockedAdd(cutSeamAddress(firstCut), 1u);
    if (pastLast < CUT_BINS) storage.InterlockedAdd(cutSeamAddress(pastLast), 0xffffffffu);
  }
  if ((f.flags & FRAG_SEED1) == 0 || f.wB <= 0.0) return;
  uint back = uint(clamp((log2(f.wB) - range.x) * scale, 0.0, float(CUT_BINS - 1)));
  if (back < front) storage.InterlockedAdd(cutEdgeAddress(back, front), 1u);
}
float cutCost(uint t) { return CUT_SEAM_COST * float(storage.Load(cutSeamAddress(t))); }
void cutSolve() {
  uint seam = 0;
  for (uint bin = 0; bin < CUT_BINS; ++bin) {
    seam += storage.Load(cutSeamAddress(bin));
    storage.Store(cutSeamAddress(bin), seam);
  }
  for (uint b = 0; b <= CUT_BINS; ++b) storage.Store(cutPrefixAddress(0, b), 0);
  for (uint a = 1; a <= CUT_BINS; ++a) {
    storage.Store(cutPrefixAddress(a, CUT_BINS), 0);
    for (uint b = CUT_BINS; b-- > 0;) {
      uint sum = storage.Load(cutPrefixAddress(a - 1, b)) + storage.Load(cutPrefixAddress(a, b + 1)) -
                 storage.Load(cutPrefixAddress(a - 1, b + 1)) + storage.Load(cutEdgeAddress(a - 1, b));
      storage.Store(cutPrefixAddress(a, b), sum);
    }
  }
  // Best score of k + 1 cuts, the last at t.
  for (uint t = 1; t < CUT_BINS; ++t) {
    storage.Store(cutBestAddress(0, t), asuint(float(storage.Load(cutPrefixAddress(t, t))) - cutCost(t)));
  }
  for (uint k = 1; k < CUT_COUNT; ++k) {
    for (uint t = k + 1; t < CUT_BINS; ++t) {
      uint reach = storage.Load(cutPrefixAddress(t, t));
      float best = -1e30;
      uint from = k;
      for (uint s = k; s < t; ++s) {
        float score = asfloat(storage.Load(cutBestAddress(k - 1, s))) + float(reach - storage.Load(cutPrefixAddress(s, t)));
        if (score > best) {
          best = score;
          from = s;
        }
      }
      storage.Store(cutBestAddress(k, t), asuint(best - cutCost(t)));
      storage.Store(cutFromAddress(k, t), from);
    }
  }
  uint last = CUT_COUNT;
  float top = -1e30;
  for (uint t2 = CUT_COUNT; t2 < CUT_BINS; ++t2) {
    float score = asfloat(storage.Load(cutBestAddress(CUT_COUNT - 1, t2)));
    if (score > top) {
      top = score;
      last = t2;
    }
  }
  uint cuts[CUT_COUNT];
  uint walk = last;
  for (uint k2 = CUT_COUNT; k2-- > 0;) {
    cuts[k2] = walk;
    if (k2 > 0) walk = storage.Load(cutFromAddress(k2, walk));
  }
  float2 range = cutRangeLog();
  uint edges = storage.Load(cutPrefixAddress(CUT_BINS, 0));
  uint minimum = max(8u, edges / 64u);
  uint active = 0, previous = 0;
  for (uint c = 0; c < CUT_COUNT; ++c) {
    uint t3 = cuts[c];
    uint gain = storage.Load(cutPrefixAddress(t3, t3)) - storage.Load(cutPrefixAddress(previous, t3));
    if (gain < minimum || range.y - range.x < CUT_MIN_SPAN) continue;
    float value = range.x + (range.y - range.x) * float(t3) / float(CUT_BINS);
    storage.Store(cutOffset + CUT_VALUES + active * 4, asuint(value));
    ++active;
    previous = t3;
  }
  for (; active < CUT_COUNT; ++active) storage.Store(cutOffset + CUT_VALUES + active * 4, asuint(1e30));
}
uint layerOfDepth(float w) {
  if (w <= 0.0) return 0;
  float at = log2(w);
  uint layer = 0;
  for (uint c = 0; c < CUT_COUNT; ++c) {
    if (at >= asfloat(storage.Load(cutOffset + CUT_VALUES + c * 4))) ++layer;
  }
  return layer;
}
void assignLayers(uint2 p) {
  uint i = indexOf(p);
  Fragment f = loadFragment(i);
  uint front = (f.flags & FRAG_VALID) != 0 ? layerOfDepth(f.wF) : 0u;
  uint back = (f.flags & FRAG_MIXED) != 0 ? min(layerOfDepth(f.wB), front) : front;
  f.flags = (f.flags & ~(63u << FRAG_FRONT_SHIFT)) | (front << FRAG_FRONT_SHIFT) | (back << FRAG_BACK_SHIFT);
  storeFragment(i, f);
}

// ---------------------------------------------------------------- hidden-surface fill
// Each layer is known where one of its fragments is visible, known empty where
// the pixel shows something nearer with a farther layer behind it (or nothing at
// all), and unknown only where both fragments belong to nearer layers. Unknown
// pixels are filled by push-pull from the layer's own fragments: colour by
// weighted mean, depth by the plane fit. The reach is unbounded and does not
// depend on the lens; known pixels keep their exact value.
//
// Being known and feeding the fill are separate: surface samples feed it by
// their coverage (sampleMoments), so pixels that cover nothing never thin the
// hidden continuation. Front parts of mixed pixels and pixels inside an edge's
// colour band carry the other surface's filtered light (and a filter's ringing),
// so they feed the fill weakly. Other pixels feed it fully even inside an edge window: the thin
// slivers of a surface visible between occluders are the best evidence of what
// continues behind them, and weakening them lets distant, differently lit parts
// of the layer decide the hidden colour (light bands at defocused edges).
static const float EDGE_FILL_WEIGHT = 1.0 / 256.0;
// Rays that fall through a gap between near surfaces end on the background layer, so a
// hidden pixel there also feeds the fill with what hides it. The weight is so small that it
// only counts where a cell of about 512 px holds none of the layer's own fragments: its
// share falls by 4 per level toward them (0.4 % at 32 px), so a silhouette never shows a
// halo of its own colour, and those rays land on a local colour, not on the light of a part
// of the layer seen far away (a table seen only at the frame's corners, under a bowl). The
// other layers stay sparse: an opaque hidden fill would make all of them full-frame sources.
static const float HIDDEN_LOCAL_WEIGHT = 1.0 / 262144.0;
float hiddenLocalWeight(uint layer) { return layer == 0 ? HIDDEN_LOCAL_WEIGHT : 0.0; }
void storeLayerSample(uint i, float4 color, float w, float depthWeight, float colorWeight, bool known) {
  storeSample(i, color, w, depthWeight, colorWeight);
  storeSampleMisc(i, known ? MISC_KNOWN : 0);
}
void storeEmptySample(uint i) {
  storeSample(i, 0.0, 0.0, 0.0, 1.0);
  storeSampleMisc(i, MISC_KNOWN | MISC_EMPTY);
}
void fillSample(uint2 p) {
  uint layer = stepLayer();
  uint i = indexOf(p);
  Fragment f = loadFragment(i);
  float4 pixel = beautyAt(p);
  uint front = frontLayer(f.flags), back = backLayer(f.flags);
  if ((f.flags & FRAG_VALID) == 0) {
    // No depth: part of the background layer without a depth plane, empty in the others.
    if (layer == 0) storeLayerSample(i, pixel, 0.0, 0.0, 1.0, true);
    else storeEmptySample(i);
    return;
  }
  float fill = (f.flags & (FRAG_MIXED | FRAG_BAND)) != 0 ? EDGE_FILL_WEIGHT : 1.0;
  if ((f.flags & FRAG_MIXED) != 0) {
    float4 nearer = pixel - (1.0 - f.alphaF) * f.back;
    // Both parts on this layer: the layer holds the whole pixel.
    if (front == layer && back == layer) storeLayerSample(i, pixel, f.wF, 1.0, fill, true);
    else if (front == layer) storeLayerSample(i, nearer, f.wF, 1.0, fill, true);
    // The back part alone is estimated from the farther surface's own samples, away
    // from the edge: the best evidence of what continues behind the silhouette.
    else if (back == layer) storeLayerSample(i, f.back, f.wB, 1.0, 1.0, true);
    else if (front < layer || back < layer) storeEmptySample(i);
    else storeLayerSample(i, pixel, 0.0, 0.0, hiddenLocalWeight(layer), false);
    return;
  }
  if (front == layer) storeLayerSample(i, pixel, f.wF, 1.0, fill, true);
  else if (front < layer) storeEmptySample(i);
  else storeLayerSample(i, pixel, 0.0, 0.0, hiddenLocalWeight(layer), false);
}
// A hidden pixel lies behind everything in front of it: the visible fragments and
// the layers above, hidden fills included. The plane fit continues a layer from
// wherever it is seen, which can be far away and nearer to the camera (a table
// seen only at the frame's near corners, continued under a deep bowl); the gather
// would then let it pass in front of what hides it. Its depth is kept at least
// EDGE_RATIO_HIGH (3 %) behind them, where the gather's ordering is fully closed.
// Layers resolve from the top down, so the layers above are final here.
float hiddenDepthLimit(uint layer, uint i) {
  Fragment f = loadFragment(i);
  float limit = 1e30;
  if ((f.flags & FRAG_VALID) != 0) limit = (f.flags & FRAG_MIXED) != 0 ? min(f.wF, f.wB) : f.wF;
  for (uint above = layer + 1; above < LAYER_COUNT; ++above) {
    float w = loadLayerW(above, i);
    if (loadLayerColor(above, i).a > 0.0 && w > 0.0) limit = min(limit, w);
  }
  return limit * exp2(-EDGE_RATIO_HIGH);
}
// A hidden part stays inside its layer's depth range, so the gather's tile culls can bound
// it by the layer. No margin at the cut: a fill continues the surface beside it, and pushing
// it back would step its radius at the silhouette where that surface comes into view, which
// shows as a line when the surface is near focus. hiddenDepthLimit keeps it behind what hides it.
float hiddenLayerW(uint layer, float w) {
  float farthest = layer == 0 ? 0.0 : exp2(asfloat(storage.Load(cutOffset + CUT_VALUES + (layer - 1) * 4)));
  if (layer == TOP_LAYER) return max(w, farthest);
  float nearest = asfloat(storage.Load(cutOffset + CUT_VALUES + layer * 4));
  if (nearest > 1e29) return max(w, farthest);
  return clamp(w, farthest, exp2(nearest));
}
void layerResolve(uint2 p) {
  uint layer = stepLayer();
  uint i = indexOf(p);
  float3 own = sampleDepth(i);
  float4 color;
  float w;
  if ((sampleMisc(i) & MISC_KNOWN) != 0) {
    // Known: kept exactly. An empty pixel carries the layer's depth continued
    // from its surfaces, where the gather's visibility trace starts its rays.
    color = sampleColor(i);
    w = own.y > 0.0 ? own.x : 0.0;
    if (own.y <= 0.0 && color.a <= 0.0) w = hiddenLayerW(layer, planeAt(resolvedMoments(p), normalizedPosition(float2(p) + 0.5)));
  } else {
    Moments m = resolvedMoments(p);
    color = momentColor(m);
    w = min(hiddenLayerW(layer, planeAt(m, normalizedPosition(float2(p) + 0.5))), hiddenDepthLimit(layer, i));
  }
  storeLayer(layer, i, color, w);
}

// ---------------------------------------------------------------- layer pyramids
// Per layer and level: mean premultiplied colour, luminance-weighted centroid ("balance") and
// positional variance (pixels, relative to the cell centre), and the coverage-
// weighted mean, minimum and maximum of w. Layers never mix, so no level holds an
// intermediate depth between two layers.
struct Cell {
  float4 color;
  float2 balance;
  float variance;
  float wMean, wMin, wMax;
};
static const uint CELL_SIZE = 32;
uint cellAddress(uint layer, uint level, uint2 cell) {
  return layerPyramidOffset + (layer * pyramidCells() + levelBase(level) + cell.y * levelSize(level).x + cell.x) * CELL_SIZE;
}
void storeCell(uint layer, uint level, uint2 cell, Cell c) {
  uint a = cellAddress(layer, level, cell);
  uint2 color = packHalf4(c.color);
  uint2 shape = uint2(f32tof16(c.balance.x) | (f32tof16(c.balance.y) << 16), asuint(c.variance));
  store.Store4(a, uint4(color, shape));
  store.Store4(a + 16, uint4(asuint(c.wMean), asuint(c.wMin), asuint(c.wMax), 0));
}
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
Cell pixelCell(uint layer, uint2 p) {
  uint i = indexOf(p);
  Cell c;
  c.color = loadLayerColor(layer, i);
  c.balance = 0;
  c.variance = 1.0 / 6.0;  // a unit box: 1/12 per axis
  c.wMean = loadLayerW(layer, i);
  c.wMin = c.color.a > 0.0 ? c.wMean : 1e30;
  c.wMax = c.color.a > 0.0 ? c.wMean : 0.0;
  return c;
}
void layerPyramid(uint2 cell) {
  uint layer = stepLayer(), level = stepLevel();
  uint2 size = levelSize(level);
  if (any(cell >= size)) return;
  float childSpan = float(1u << (level - 1));
  float area = 0, mass = 0, coverage = 0, wSum = 0;
  float4 color = 0;
  float2 balance = 0;
  float second = 0;
  float wMin = 1e30, wMax = 0;
  Cell children[4];
  float2 offsets[4];
  float masses[4];
  for (uint k = 0; k < 4; ++k) {
    uint2 child = cell * 2 + uint2(k & 1, k >> 1);
    uint2 childSize = level == 1 ? uint2(width, height) : levelSize(level - 1);
    masses[k] = -1;
    if (child.x >= childSize.x || child.y >= childSize.y) continue;
    Cell c;
    // Level zero aliases the destination pyramid; do not read the unused branch.
    [branch] if (level == 1) {
      c = pixelCell(layer, child);
    } else {
      c = loadCell(layer, level - 1, child);
    }
    // Child centre relative to this cell's centre, in pixels.
    offsets[k] = (float2(k & 1, k >> 1) - 0.5) * childSpan;
    float m = max(luminance(c.color), 0.0) + 1e-6;
    children[k] = c;
    masses[k] = m;
    area += 1;
    color += c.color;
    mass += m;
    balance += m * (offsets[k] + c.balance);
    coverage += c.color.a;
    wSum += c.color.a * c.wMean;
    wMin = min(wMin, c.wMin);
    wMax = max(wMax, c.wMax);
  }
  Cell result;
  result.color = color / max(area, 1.0);
  result.balance = balance / max(mass, 1e-12);
  for (uint j = 0; j < 4; ++j) {
    if (masses[j] < 0.0) continue;
    float2 d = offsets[j] + children[j].balance - result.balance;
    second += masses[j] * (children[j].variance + dot(d, d));
  }
  result.variance = second / max(mass, 1e-12);
  result.wMean = coverage > 0.0 ? wSum / coverage : 0.0;
  result.wMin = wMin;
  result.wMax = wMax;
  storeCell(layer, level, cell, result);
}

// ---------------------------------------------------------------- views
float softClamp(float radius, float maximum) {
  float knee = 0.7 * maximum, magnitude = abs(radius);
  if (magnitude <= knee) return radius;
  float span = maximum - knee;
  float e = exp(-2.0 * (magnitude - knee) / span);
  return sign(radius) * (knee + span * (1.0 - e) / (1.0 + e));
}
// Row bytes of a lens map, and where map B starts; lensOffset is A. The job layout
// places them (focus_blur_layout in focus_blur_compute.cpp).
uint lensRowBytes() { return (width * 16 + 255) & ~255u; }
uint lensMapBytes() { return (lensMaps & 1) != 0 ? (height * lensRowBytes() + 511) & ~511u : 0u; }

// The thin lens at a pixel (focus_blur_lens in src/document/focus_blur.cpp).
float signedRadius(uint2 p, float w) {
  float focus = focusDistance, stop = fStop, focal = focalLength, sensor = sensorWidth;
  float scale = blurScale, maximum = maximumBlur;
  if ((lensMaps & 1) != 0) {
    float4 a = asfloat(storage.Load4(lensOffset + imageRow(p.y, lensBottomUp) * lensRowBytes() + p.x * 16));
    float4 b = asfloat(storage.Load4(lensOffset + lensMapBytes() + imageRow(p.y, lensBBottomUp) * lensRowBytes() + p.x * 16));
    // A: focus distance, f-stop, focal length; B: sensor width, blur scale, maximum blur.
    focus = a.x; stop = max(a.y, 0.01); focal = max(a.z, 0.01);
    sensor = max(b.x, 0.01); scale = b.y; maximum = max(b.z, 1.0);
  }
  float focusMm = focus * unitMillimeters;
  float gap = max(focusMm - focal, focal * 1e-3);
  float gain = 0.5 * (focal / stop) * focal / gap * (imageWidthPixels / sensor) * scale;
  return softClamp(gain * (1.0 - focus * w), maximum);
}
float3 grey(float4 c) {
  float l = max(luminance(c), 0.0);
  return (l / (1.0 + l)).xxx;
}
static const float3 LAYER_TINTS[5] = {
  float3(0.20, 0.45, 1.00), float3(0.25, 0.85, 0.35), float3(1.00, 0.35, 0.25), float3(1.00, 0.85, 0.20), float3(0.80, 0.30, 0.95)
};
void viewPixel(uint2 p) {
  float4 pixel = beautyAt(p);
  if (view == VIEW_FOCUS) {
    float z;
    bool valid = depthOf(depthRenderAt(p), z);
    float c = valid ? signedRadius(p, wOf(z)) : 0.0;
    float strength = valid ? saturate(log2(1.0 + abs(c)) / log2(1.0 + max(maximumBlur, 2.0))) : 0.0;
    float3 tint = c >= 0.0 ? float3(1.0, 0.55, 0.10) : float3(0.10, 0.55, 1.0);
    float3 base = grey(pixel) * (abs(c) < 0.5 ? 1.0 : 0.6);
    writeOutput(p, float4(lerp(base, tint, strength), 1.0));
    return;
  }
  uint i = indexOf(p);
  if (view == VIEW_LAYERS) {
    Fragment f = loadFragment(i);
    float3 tint = LAYER_TINTS[frontLayer(f.flags)];
    if ((f.flags & FRAG_MIXED) != 0) tint = lerp(LAYER_TINTS[backLayer(f.flags)], tint, f.alphaF);
    if ((f.flags & FRAG_VALID) == 0) tint = 0.15;
    writeOutput(p, float4(tint * (0.35 + 0.65 * grey(pixel)), 1.0));
    return;
  }
  // One layer as stored, premultiplied with its coverage: the canvas grid shows where it is empty.
  uint layer = min(view - VIEW_LAYER0, TOP_LAYER);
  writeOutput(p, loadLayerColor(layer, i));
}

// ---------------------------------------------------------------- entry
[numthreads(16, 16, 1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint3 id : SV_DispatchThreadID, uint thread : SV_GroupIndex) {
  uint s = step();
  if (s == STEP_UNMIX) {
    // Every thread joins the tile load before any returns.
    loadTile(group.xy, thread);
    GroupMemoryBarrierWithGroupSync();
    if (id.x < width && id.y < height) unmix(id.xy, int2(local.xy));
    return;
  }
  if (s == STEP_ARM) { if (thread == 0) arm(); return; }
  if (s == STEP_STATS) { if (thread == 0) stats(); return; }
  if (s == STEP_CUT_CLEAR) { if (thread == 0) cutClear(); return; }
  if (s == STEP_CUT_SOLVE) { if (thread == 0) cutSolve(); return; }
  if (s == STEP_FINISH) { if (thread == 0) finish(); return; }
  if (s == STEP_ROWS || s == STEP_COLS) {
    if (local.y < 4) scanLine(group.x * 64 + local.y * 16 + local.x, s == STEP_ROWS);
    return;
  }
  if (s == STEP_PUSH) { push(id.xy); return; }
  if (s == STEP_PULL) { pull(id.xy); return; }
  if (s == STEP_LAYER_PYRAMID) { layerPyramid(id.xy); return; }
  if (id.x >= width || id.y >= height) return;
  uint2 p = id.xy;
  if (s == STEP_COMPARE) compareInputs(p);
  else if (s == STEP_INGEST) ingest(p);
  else if (s == STEP_CUT_RANGE) cutRange(p);
  else if (s == STEP_CUT_COUNT) cutCount(p);
  else if (s == STEP_ASSIGN_LAYERS) assignLayers(p);
  else if (s == STEP_FILL_SAMPLE) fillSample(p);
  else if (s == STEP_LAYER_RESOLVE) layerResolve(p);
  else if (s == STEP_VIEW) viewPixel(p);
}
