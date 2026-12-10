// Flood Fill (docs/features/texture-maps.md section 6): one value per island of the
// classified input. Islands are labelled with the shared connected_labels.hlsli
// (Remove Small Details' labeller), 4-connected. Inside a wrapping Pattern the cell
// is a torus: edge pixels join their lattice neighbours on the opposite edge (Brick
// rows and Half-drop columns shifted), after the plain labelling has recorded each
// pixel's "piece" (its island cut at the cell edges). Pieces are moved next to their
// island's root piece by the lattice translation nearest to it, so a wrapped
// island's area and centroid are those of one connected shape, folded back into
// the cell. Areas and centroid sums are exact fixed-point integers (coverage in
// 1/255 units, coordinates in half pixels) accumulated once per run of equal labels.
// Nothing is read back; the final pass writes the value image.
#ifdef VECTO_SPIRV
[[vk::push_constant]] cbuffer Parameters {
#else
cbuffer Parameters : register(b0) {
#endif
  uint width, height, pitch, phase;
  uint labelOffset, pieceOffset, recordOffset, extentOffset;
  uint offsetOffset, paramsOffset, globalOffset, inputBottomUp;
  uint paramsBottomUp, outputOffset, mode, outputKind;
  uint flags, seed;
  int shiftX, shiftY;
  float minimumUnits, tolerance, angle, variation;
  float keyScaleX, keyScaleY, keyOffsetX, keyOffsetY;
  float centerScaleX, centerScaleY;
};
#ifdef VECTO_SPIRV
[[vk::binding(0, 0)]]
#endif
globallycoherent RWByteAddressBuffer storage : register(u0);
static const uint NONE = 0xffffffff;
static const float AREA_UNITS = 255.0;
static const uint WRAP_X = 1, WRAP_Y = 2, PARAMS = 4;
// Output kinds (core::FloodFillOutput order).
static const uint RANDOM_GRAY = 0, RANDOM_COLOR = 1, GRADIENT = 2, SIZE = 3, CENTER = 4;
float4 loadPixel(uint base, uint bottomUp, uint i) {
  uint y = i / width, x = i % width;
  uint2 c = storage.Load2(base + (bottomUp != 0 ? height-1-y : y)*pitch + x*8);
  return float4(f16tof32(c.x), f16tof32(c.x >> 16), f16tof32(c.y), f16tof32(c.y >> 16));
}
float4 pixel(uint i) { return loadPixel(0, inputBottomUp, i); }
float3 lab(float3 c) {
  float3 lms = float3(dot(c,float3(.4122214708,.5363325363,.0514459929)),
    dot(c,float3(.2119034982,.6806995451,.1073969566)),
    dot(c,float3(.0883024619,.2817188376,.6299787005)));
  lms = sign(lms)*pow(abs(lms),1.0/3.0);
  return float3(dot(lms,float3(.2104542553,.7936177850,-.0040720468)),
    dot(lms,float3(1.9779984951,-2.4285922050,.4505937099)),
    dot(lms,float3(.0259040371,.7827717662,-.8086757660)));
}
// Mask input is pre-classified (red over alpha marks island pixels); in Color mode
// every visible pixel belongs to an island.
bool island(uint i) {
  float4 c = pixel(i);
  if (c.a <= 1e-8) return false;
  return mode != 0 || c.r >= .5*c.a;
}
bool connects(uint i, uint j, bool diagonal) {
  if (!island(i) || !island(j)) return false;
  if (mode == 0) return true;
  float4 a = pixel(i), b = pixel(j);
  float3 d = lab(a.rgb/max(a.a,1e-8)) - lab(b.rgb/max(b.a,1e-8));
  return dot(d,d) <= tolerance*tolerance;
}
#include "connected_labels.hlsli"
uint piece(uint i) { return (flags & (WRAP_X|WRAP_Y)) != 0 ? storage.Load(pieceOffset + 4*i) : label(i); }

// 64-bit fixed point as uint2 (low, high) words.
uint2 mul64(uint a, uint b) {
  uint al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16;
  uint ll = al*bl, lh = al*bh, hl = ah*bl, hh = ah*bh;
  uint mid = (ll >> 16) + (lh & 0xffff) + (hl & 0xffff);
  return uint2((ll & 0xffff) | (mid << 16), hh + (lh >> 16) + (hl >> 16) + (mid >> 16));
}
uint2 add64(uint2 a, uint2 b) {
  uint low = a.x + b.x;
  return uint2(low, a.y + b.y + (low < a.x ? 1 : 0));
}
uint2 negate64(uint2 a) { return add64(uint2(~a.x, ~a.y), uint2(1, 0)); }
uint2 signedMul64(uint a, int b) { uint2 r = mul64(a, uint(abs(b))); return b < 0 ? negate64(r) : r; }
float signed64(uint2 a) {
  bool negative = (a.y & 0x80000000) != 0;
  uint2 m = negative ? negate64(a) : a;
  float v = float(m.y)*4294967296.0 + float(m.x);
  return negative ? -v : v;
}
void atomicAdd64(uint address, uint2 value) {
  uint previous;
  storage.InterlockedAdd(address, value.x, previous);
  uint high = value.y + (previous > 0xffffffff - value.x ? 1 : 0);
  if (high != 0) storage.InterlockedAdd(address + 4, high, previous);
}
// Records per root pixel: area (uint2), x sum and y sum (uint2, half pixels), 24 bytes.
uint record(uint r) { return recordOffset + 24*r; }
uint area(uint r) {
  uint2 a = storage.Load2(record(r));
  return a.y != 0 ? 0xffffffff : a.x;
}
// The unwrapped centroid (pixel units) of a piece or island.
float2 meanPosition(uint r) {
  float units = max(float(storage.Load(record(r))), 1.0);
  float2 sums = float2(signed64(storage.Load2(record(r) + 8)), signed64(storage.Load2(record(r) + 16)));
  return sums/(2*units);
}
bool small(uint r) { return float(area(r)) < minimumUnits; }

// The cell lattice: A = (width, shiftY) and B = (shiftX, height), as the FX wrap shader.
float2 fold(float2 c) {
  float w = float(width), h = float(height);
  bool wx = (flags & WRAP_X) != 0, wy = (flags & WRAP_Y) != 0;
  if (shiftY == 0) {
    if (wy) { float row = floor(c.y/h); c -= row*float2(shiftX, h); }
    if (wx) c.x -= floor(c.x/w)*w;
  } else {
    if (wx) { float column = floor(c.x/w); c -= column*float2(w, shiftY); }
    if (wy) c.y -= floor(c.y/h)*h;
  }
  return c;
}

uint mixBits(uint h) {
  h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
  return h;
}
float random(int2 key, uint channel) {
  uint h = mixBits(seed ^ mixBits(uint(key.x) ^ mixBits(uint(key.y) ^ mixBits(channel + 0x9e3779b9u))));
  return float(h >> 8)*(1.0/16777216.0);
}
int2 islandKey(float2 c) {
  return int2(round(c*float2(keyScaleX, keyScaleY) + float2(keyOffsetX, keyOffsetY)));
}

// Segmented scans over runs of equal keys in the row-major lanes of one tile: the
// last lane of a run holds its total, so one global atomic per run remains.
groupshared uint runKey[256];
groupshared uint runHead[256];
groupshared uint runA[256];
groupshared uint runB[256];
groupshared uint runC[256];
void scanRuns(uint lane, uint key, uint3 value, bool extremes) {
  runKey[lane] = key; runA[lane] = value.x; runB[lane] = value.y; runC[lane] = value.z;
  GroupMemoryBarrierWithGroupSync();
  runHead[lane] = lane == 0 || runKey[lane] != runKey[max(int(lane)-1,0)] ? 1 : 0;
  GroupMemoryBarrierWithGroupSync();
  for (uint offset = 1; offset < 256; offset *= 2) {
    uint a = runA[lane], b = runB[lane], c = runC[lane], head = runHead[lane];
    if (lane >= offset && head == 0) {
      if (extremes) {
        a = min(a, runA[lane-offset]); b = max(b, runB[lane-offset]);
      } else {
        a += runA[lane-offset]; b += runB[lane-offset]; c += runC[lane-offset];
      }
      head |= runHead[lane-offset];
    }
    GroupMemoryBarrierWithGroupSync();
    runA[lane] = a; runB[lane] = b; runC[lane] = c; runHead[lane] = head;
    GroupMemoryBarrierWithGroupSync();
  }
}
bool runEnd(uint lane) { return runKey[lane] != NONE && (lane == 255 || runKey[lane] != runKey[min(lane+1,255u)]); }

[numthreads(16,16,1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex) {
  uint x = group.x*16 + local.x, y = group.y*16 + local.y;
  bool inside = x < width && y < height;
  uint i = y*width + x;
  if (phase == 1) { labelTile(group, local, lane, inside, 2); return; }
  if (phase == 4) {
    // Area and centroid sums per piece (per island without wrapping).
    bool member = inside && island(i);
    uint units = member ? uint(round(saturate(pixel(i).a)*AREA_UNITS)) : 0;
    scanRuns(lane, member ? piece(i) : NONE, uint3(units, units*(2*local.x+1), units*(2*local.y+1)), false);
    if (runEnd(lane)) {
      uint r = runKey[lane], total = runA[lane];
      atomicAdd64(record(r), uint2(total, 0));
      atomicAdd64(record(r) + 8, add64(mul64(32*group.x, total), uint2(runB[lane], 0)));
      atomicAdd64(record(r) + 16, add64(mul64(32*group.y, total), uint2(runC[lane], 0)));
    }
    return;
  }
  if (phase == 6) {
    // Gradient: each island's extent along its own direction, in 1/16 pixels.
    uint key = NONE, encoded = 0;
    if (inside && island(i)) {
      uint r = label(i);
      if (!small(r)) {
        float2 direction = asfloat(storage.Load2(record(r) + 16));
        float2 position = float2(x, y) + .5;
        if ((flags & (WRAP_X|WRAP_Y)) != 0) position += float2(asint(storage.Load2(offsetOffset + 8*piece(i))));
        key = r;
        // Flipping the sign bit orders signed values as unsigned ones.
        encoded = asuint(int(clamp(round(dot(position, direction)*16), -2.0e9, 2.0e9))) ^ 0x80000000;
      }
    }
    scanRuns(lane, key, uint3(encoded, encoded, 0), true);
    if (runEnd(lane)) {
      uint ignored, r = runKey[lane];
      storage.InterlockedMin(extentOffset + 8*r, runA[lane], ignored);
      storage.InterlockedMax(extentOffset + 8*r + 4, runB[lane], ignored);
    }
    return;
  }
  if (!inside) return;
  if (phase == 0) {
    storage.Store2(record(i), uint2(0,0));
    storage.Store4(record(i) + 8, uint4(0,0,0,0));
    if (outputKind == GRADIENT) storage.Store2(extentOffset + 8*i, uint2(NONE, 0));
    if ((flags & (WRAP_X|WRAP_Y)) != 0) storage.Store2(offsetOffset + 8*i, uint2(0, 0));
    if (i == 0) storage.Store(globalOffset, 0);
    return;
  }
  if (phase == 2) { joinTileBorders(x, y, 2); return; }
  if (phase == 3) {
    flattenLabel(i);
    if ((flags & (WRAP_X|WRAP_Y)) != 0) storage.Store(pieceOffset + 4*i, label(i));
    return;
  }
  if (phase == 10) {
    // Torus joins: the left column meets the right one and the top row the bottom one,
    // shifted along the lattice.
    if (x == 0 && (flags & WRAP_X) != 0) {
      uint j = ((y + uint(shiftY % int(height) + int(height))) % height)*width + width - 1;
      if (connects(i, j, false)) joinGlobal(i, j);
    }
    if (y == 0 && (flags & WRAP_Y) != 0) {
      uint j = (height - 1)*width + (x + uint(shiftX % int(width) + int(width))) % width;
      if (connects(i, j, false)) joinGlobal(i, j);
    }
    return;
  }
  if (phase == 11) { flattenLabel(i); return; }
  if (phase == 12 || phase == 13) {
    // Pieces of a wrapped island: 12 moves each piece beside its island's root piece by
    // the nearest lattice translation, 13 adds it into the root's record.
    if (!island(i) || piece(i) != i) return;
    uint r = label(i);
    if (r == i) return;
    if (phase == 13) {
      atomicAdd64(record(r), storage.Load2(record(i)));
      atomicAdd64(record(r) + 8, storage.Load2(record(i) + 8));
      atomicAdd64(record(r) + 16, storage.Load2(record(i) + 16));
      return;
    }
    float2 c = meanPosition(i), target = meanPosition(r);
    int2 a = int2(width, shiftY), b = int2(shiftX, height), best = int2(0,0);
    float nearest = 3.4e38;
    int mx = (flags & WRAP_X) != 0 ? 1 : 0, my = (flags & WRAP_Y) != 0 ? 1 : 0;
    for (int m = -mx; m <= mx; ++m) for (int n = -my; n <= my; ++n) {
      int2 t = m*a + n*b;
      float2 d = c + float2(t) - target;
      if (dot(d,d) < nearest) { nearest = dot(d,d); best = t; }
    }
    storage.Store2(offsetOffset + 8*i, asuint(best));
    uint units = storage.Load(record(i));
    storage.Store2(record(i) + 8, add64(storage.Load2(record(i) + 8), signedMul64(units, 2*best.x)));
    storage.Store2(record(i) + 16, add64(storage.Load2(record(i) + 16), signedMul64(units, 2*best.y)));
    return;
  }
  if (phase == 5) {
    // Each island root: the largest area and, in place of its sums, the folded centroid
    // and the Gradient direction (record words 2-5).
    if (!island(i) || label(i) != i) return;
    uint units = area(i);
    float2 c = fold(meanPosition(i));
    float turn = angle, spread = variation;
    if ((flags & PARAMS) != 0) {
      uint2 at = uint2(clamp(c, float2(0,0), float2(width-1, height-1)));
      float4 p = loadPixel(paramsOffset, paramsBottomUp, at.y*width + at.x);
      turn = p.r*360; spread = p.g*180;
    }
    float theta = radians(turn + spread*(2*random(islandKey(c), 3) - 1));
    storage.Store2(record(i), uint2(units, 0));
    storage.Store4(record(i) + 8, asuint(float4(c, cos(theta), sin(theta))));
    uint ignored;
    if (!small(i)) storage.InterlockedMax(globalOffset, units, ignored);
    return;
  }
  // phase 7: the value image. Background, crumbs and transparent pixels are black.
  float3 value = float3(0,0,0);
  if (island(i)) {
    uint r = label(i);
    if (!small(r)) {
      float2 c = asfloat(storage.Load2(record(r) + 8));
      int2 key = islandKey(c);
      if (outputKind == RANDOM_GRAY) value = random(key, 0).xxx;
      else if (outputKind == RANDOM_COLOR) value = float3(random(key, 0), random(key, 1), random(key, 2));
      else if (outputKind == SIZE) value = sqrt(float(area(r))/max(float(storage.Load(globalOffset)), 1.0)).xxx;
      else if (outputKind == CENTER) value = float3(c*float2(centerScaleX, centerScaleY), 0);
      else {
        float2 direction = asfloat(storage.Load2(record(r) + 16));
        float2 position = float2(x, y) + .5;
        if ((flags & (WRAP_X|WRAP_Y)) != 0) position += float2(asint(storage.Load2(offsetOffset + 8*piece(i))));
        uint2 extent = storage.Load2(extentOffset + 8*r);
        float low = float(asint(extent.x ^ 0x80000000))/16, high = float(asint(extent.y ^ 0x80000000))/16;
        value = (high > low ? saturate((dot(position, direction) - low)/(high - low)) : .5).xxx;
      }
    }
  }
  storage.Store2(outputOffset + y*pitch + x*8, uint2(f32tof16(value.r) | (f32tof16(value.g) << 16),
    f32tof16(value.b) | (f32tof16(1.0) << 16)));
}
