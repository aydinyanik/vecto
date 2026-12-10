// Remove Small Details: exact connected-component cleanup of the incoming FX raster.
// Regions are labelled with the shared connected_labels.hlsli. Coverage-weighted areas (and Color sums) accumulate once per run of
// equal labels. One byte-address buffer also carries the image transfer.
// A Vulkan push-constant block takes no binding: register(b0) would decorate it with one,
// which is invalid SPIR-V.
#ifdef VECTO_SPIRV
[[vk::push_constant]] cbuffer Parameters {
#else
cbuffer Parameters : register(b0) {
#endif
  uint width, height, pitch, phase;
  uint labelOffset, classOffset, areaOffset, sumOffset;
  uint choiceOffset, outputOffset, inputBottomUp, mode;
  uint picked, target;
  float maximumArea, threshold, tolerance, targetR;
  float targetG, targetB;
};
#ifdef VECTO_SPIRV
[[vk::binding(0, 0)]]
#endif
globallycoherent RWByteAddressBuffer storage : register(u0);
// Mask classes; Color mode uses only BLACK (opaque) and CLEAR.
static const uint BLACK = 0, WHITE = 1, CLEAR = 2, NONE = 0xffffffff;
// Areas use two uint words in 1/255-pixel units. Each run adds its low word
// atomically and carries into the high word before the next dispatch reads it.
static const float AREA_UNITS = 255.0;
float4 pixel(uint i) {
  uint y = i / width, x = i % width;
  uint2 c = storage.Load2((inputBottomUp != 0 ? height-1-y : y)*pitch + x*8);
  return float4(f16tof32(c.x), f16tof32(c.x >> 16), f16tof32(c.y), f16tof32(c.y >> 16));
}
float luminance(float4 c) { return dot(c.rgb/max(c.a,1e-8), float3(.2126,.7152,.0722)); }
float3 lab(float3 c) {
  float3 lms = float3(dot(c,float3(.4122214708,.5363325363,.0514459929)),
    dot(c,float3(.2119034982,.6806995451,.1073969566)),
    dot(c,float3(.0883024619,.2817188376,.6299787005)));
  lms = sign(lms)*pow(abs(lms),1.0/3.0);
  return float3(dot(lms,float3(.2104542553,.7936177850,-.0040720468)),
    dot(lms,float3(1.9779984951,-2.4285922050,.4505937099)),
    dot(lms,float3(.0259040371,.7827717662,-.8086757660)));
}
float3 oklab(uint i) { float4 c = pixel(i); return lab(c.rgb/max(c.a,1e-8)); }
uint category(uint i) { return storage.Load(classOffset + 4*i); }
float area(uint r) {
  uint2 value = storage.Load2(areaOffset + 8*r);
  return float(value.x) + float(value.y)*4294967296.0;
}
bool small(uint r) { return float(area(r)) <= maximumArea*AREA_UNITS + .5; }
float4 sum(uint r) { return asfloat(storage.Load4(sumOffset + 16*r)); }
float3 meanLab(uint r) { float4 s = sum(r); return lab(s.rgb/max(s.a,1e-8)); }
// Mask: black is 8-connected and white 4-connected, a consistent digital topology:
// a thin diagonal ink line stays one shape and never lets enclosed paper leak out.
bool connects(uint i, uint j, bool diagonal) {
  uint a = category(i), b = category(j);
  if (a == CLEAR || b == CLEAR) return false;
  if (mode == 0) return a == b && (!diagonal || a == BLACK);
  float3 d = oklab(i) - oklab(j);
  return dot(d,d) <= tolerance*tolerance;
}
#include "connected_labels.hlsli"
void add(uint address, float value) {
  uint old = storage.Load(address), observed;
  for (;;) {
    storage.InterlockedCompareExchange(address, old, asuint(asfloat(old)+value), observed);
    if (observed == old) break;
    old = observed;
  }
}
groupshared uint runRoot[256];
groupshared uint runHead[256];
groupshared float4 runSum[256];
groupshared uint runArea[256];
// Lanes are row-major within the tile, so a flat region is one run per tile: a
// segmented scan leaves one global atomic per run instead of one per pixel.
void aggregate(bool inside, uint i, uint lane) {
  uint r = NONE; float4 c = float4(0,0,0,0); uint units = 0;
  if (inside && category(i) != CLEAR) {
    r = label(i); c = pixel(i); units = uint(round(saturate(c.a)*AREA_UNITS));
  }
  runRoot[lane] = r; runSum[lane] = c; runArea[lane] = units;
  GroupMemoryBarrierWithGroupSync();
  runHead[lane] = lane == 0 || runRoot[lane] != runRoot[max(int(lane)-1,0)] ? 1 : 0;
  GroupMemoryBarrierWithGroupSync();
  for (uint offset = 1; offset < 256; offset *= 2) {
    float4 value = runSum[lane]; uint count = runArea[lane];
    uint head = runHead[lane];
    if (lane >= offset && head == 0) {
      value += runSum[lane-offset]; count += runArea[lane-offset];
      head |= runHead[lane-offset];
    }
    GroupMemoryBarrierWithGroupSync();
    runSum[lane] = value; runArea[lane] = count; runHead[lane] = head;
    GroupMemoryBarrierWithGroupSync();
  }
  if (r != NONE && (lane == 255 || runRoot[lane] != runRoot[min(lane+1,255u)])) {
    uint ignored;
    uint areaAddress = areaOffset + 8*r;
    uint units = runArea[lane];
    storage.InterlockedAdd(areaAddress, units, ignored);
    if (ignored > 0xffffffffu - units) {
      uint carry;
      storage.InterlockedAdd(areaAddress + 4, 1u, carry);
    }
    if (mode != 0) {
      float4 value = runSum[lane]; uint address = sumOffset + 16*r;
      add(address, value.r); add(address+4, value.g); add(address+8, value.b); add(address+12, value.a);
    }
  }
}
[numthreads(16,16,1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex) {
  uint x = group.x*16 + local.x, y = group.y*16 + local.y;
  bool inside = x < width && y < height;
  uint i = y*width + x;
  if (phase == 1) {
    labelTile(group, local, lane, inside, 4);
    if (!inside) return;
    storage.Store2(areaOffset + 8*i, uint2(0,0));
    if (mode != 0) {
      storage.Store4(sumOffset + 16*i, uint4(0,0,0,0));
      storage.Store2(choiceOffset + 8*i, uint2(NONE,NONE));
    }
    return;
  }
  if (phase == 4) { aggregate(inside, i, lane); return; }
  if (!inside) return;
  if (phase == 0) {
    float4 c = pixel(i);
    uint value = c.a <= 1e-8 ? CLEAR : mode == 0 && luminance(c) >= threshold ? WHITE : BLACK;
    storage.Store(classOffset + 4*i, value);
    return;
  }
  if (phase == 2) { joinTileBorders(x, y, 4); return; }
  if (phase == 3) { flattenLabel(i); return; }
  if (phase == 5 || phase == 6) {
    // Mask removal pass: 5 turns small black islands white, 6 small white holes black.
    uint victim = phase == 5 ? BLACK : WHITE;
    if (category(i) == victim && small(label(i))) storage.Store(classOffset + 4*i, victim == BLACK ? WHITE : BLACK);
    return;
  }
  if (phase == 7 || phase == 8) {
    // Color: each small region proposes its most similar touching surviving region.
    if (category(i) == CLEAR) return;
    uint r = label(i);
    if (!small(r)) return;
    float3 m = meanLab(r);
    if (picked != 0 && length(m - lab(float3(targetR,targetG,targetB))) > tolerance) return;
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
      int nx = int(x) + dx, ny = int(y) + dy;
      if (nx < 0 || ny < 0 || nx >= int(width) || ny >= int(height)) continue;
      uint j = uint(ny)*width + uint(nx);
      if (category(j) == CLEAR) continue;
      uint n = label(j);
      if (n == r || small(n)) continue;
      float3 d = m - meanLab(n);
      uint distance = asuint(dot(d,d)), ignored;
      if (phase == 7) storage.InterlockedMin(choiceOffset + 8*r, distance, ignored);
      else if (distance == storage.Load(choiceOffset + 8*r)) storage.InterlockedMin(choiceOffset + 8*r + 4, n, ignored);
    }
    return;
  }
  // phase 9: output. Surviving pixels keep their exact input values and alpha.
  float4 original = pixel(i), result = original;
  uint value = category(i);
  if (value != CLEAR) {
    if (mode == 0) {
      uint before = luminance(original) >= threshold ? WHITE : BLACK;
      if (value != before) result = float4((value == WHITE ? float3(1,1,1) : float3(0,0,0))*original.a, original.a);
    } else {
      uint n = storage.Load(choiceOffset + 8*label(i) + 4);
      if (n != NONE) { float4 s = sum(n); result = float4(s.rgb/max(s.a,1e-8)*original.a, original.a); }
    }
  }
  storage.Store2(outputOffset + y*pitch + x*8, uint2(f32tof16(result.r) | (f32tof16(result.g) << 16),
    f32tof16(result.b) | (f32tof16(result.a) << 16)));
}
