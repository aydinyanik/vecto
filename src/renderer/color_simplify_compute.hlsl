// GPU connected components, coverage-weighted reduction and small-island merging.
// One byte-address buffer also receives/supplies the image transfer, so no CPU
// pixel/label readback is needed and Skia textures need no storage-image usage.
// Regions are labelled per 16x16 tile in groupshared memory, joined across tile
// borders with lock-free union-find (the smaller pixel index becomes the root) and
// flattened. A merge round that attaches anything writes the group counts of the
// passes that follow it; once a round attaches nothing, they launch no groups.
// A Vulkan push-constant block takes no binding: register(b0) would decorate it with one,
// which is invalid SPIR-V.
#ifdef VECTO_SPIRV
[[vk::push_constant]] cbuffer Parameters {
#else
cbuffer Parameters : register(b0) {
#endif
  uint width, height, pitch, phase;
  uint parentOffset, statsOffset, distanceOffset, neighborOffset;
  uint outputOffset, inputBottomUp, outputBottomUp, outputMode;
  float minimumArea, tolerance, lightness, chroma;
  float outlineWidth, outlineR, outlineG, outlineB;
  float outlineA;
  uint controlOffset;
};
#ifdef VECTO_SPIRV
[[vk::binding(0, 0)]]
#endif
globallycoherent RWByteAddressBuffer storage : register(u0);
static const uint NONE = 0xffffffff;
// Reads that overlap interlocked updates must themselves be atomic.
uint atomicRead(uint address) {
  uint value;
  storage.InterlockedAdd(address, 0u, value);
  return value;
}
void atomicWrite(uint address, uint value) {
  uint ignored;
  storage.InterlockedExchange(address, value, ignored);
}
uint parent(uint i) { return storage.Load(parentOffset + 4*i); }
uint root(uint i) {
  uint next = atomicRead(parentOffset + 4*i);
  while (i != next) { i = next; next = atomicRead(parentOffset + 4*i); }
  return i;
}
float4 pixel(uint i) {
  uint y = i / width, x = i % width;
  uint2 c = storage.Load2((inputBottomUp != 0 ? height-1-y : y)*pitch + x*8);
  return float4(f16tof32(c.x), f16tof32(c.x >> 16), f16tof32(c.y), f16tof32(c.y >> 16));
}
float3 lab(float3 c) {
  float3 lms = float3(dot(c,float3(.4122214708,.5363325363,.0514459929)),
    dot(c,float3(.2119034982,.6806995451,.1073969566)),
    dot(c,float3(.0883024619,.2817188376,.6299787005)));
  lms = sign(lms)*pow(abs(lms),1.0/3.0);
  return float3(dot(lms,float3(.2104542553,.7936177850,-.0040720468))*lightness,
    dot(lms,float3(1.9779984951,-2.4285922050,.4505937099))*chroma,
    dot(lms,float3(.0259040371,.7827717662,-.8086757660))*chroma);
}
// Zero-alpha light (see skia_light_alpha_sksl.hpp) is weighted by its brightest channel.
float lightWeight(float4 c, float threshold) {
  return c.a > threshold ? c.a : max(c.a, clamp(max(max(c.r, c.g), c.b), 0.0, 1.0));
}
float3 lightStraight(float4 c, float threshold) {
  float w = lightWeight(c, threshold);
  return w > 0.0 ? c.rgb / w : float3(0,0,0);
}
float3 color(uint i) { return lab(lightStraight(pixel(i),1e-8)); }
float4 sum(uint r) { return asfloat(storage.Load4(statsOffset + 16*r)); }
float3 mean(uint r) { float4 s = sum(r); return lab(s.rgb/max(s.a,1e-8)); }
void add(uint address, float value) {
  uint old = atomicRead(address), observed;
  for (;;) {
    storage.InterlockedCompareExchange(address,old,asuint(asfloat(old)+value),observed);
    if (observed == old) break;
    old = observed;
  }
}
// Initial regions join touching opaque pixels within tolerance that share an
// OKLab cell. Pairwise similarity alone chains an entire gradient into one
// component; the cell bounds the initial region's full color diameter. Cells are
// centered on zero so neutral colors do not straddle chroma boundaries.
bool connects(uint i, uint j) {
  if (lightWeight(pixel(i),1e-8) <= 1e-8 || lightWeight(pixel(j),1e-8) <= 1e-8) return false;
  float3 c = color(i), other = color(j), d = c - other;
  if (dot(d,d) > tolerance*tolerance) return false;
  if (tolerance <= 0) return true;
  float cellScale = 1.73205080757/tolerance;
  return all(floor(c*cellScale+.5) == floor(other*cellScale+.5));
}
// Neighbors visited once per undirected 8-connected edge: left, up-left, up, up-right.
static const int2 BACKWARD[4] = { int2(-1,0), int2(-1,-1), int2(0,-1), int2(1,-1) };
groupshared uint tileParent[256];
uint tileParentRead(uint index) {
  uint value;
  InterlockedAdd(tileParent[index], 0u, value);
  return value;
}
uint findTile(uint a) {
  uint p = tileParentRead(a);
  while (p != a) { a = p; p = tileParentRead(a); }
  return a;
}
void joinTile(uint a, uint b) {
  for (;;) {
    a = findTile(a); b = findTile(b);
    if (a == b) return;
    uint high = max(a,b), low = min(a,b), previous;
    InterlockedMin(tileParent[high], low, previous);
    if (previous == high) return;
    if (a == high) a = previous; else b = previous;
  }
}
void join(uint a, uint b) {
  for (;;) {
    a = root(a); b = root(b);
    if (a == b) return;
    uint high = max(a,b), low = min(a,b), previous;
    storage.InterlockedMin(parentOffset + 4*high, low, previous);
    if (previous == high) return;
    if (a == high) a = previous; else b = previous;
  }
}
groupshared uint runRoot[256];
groupshared uint runHead[256];
groupshared float4 runSum[256];
// Lanes are row-major within the tile, so a flat region is one run per tile: a
// segmented scan leaves one global update per run instead of one per pixel.
void aggregate(bool inside, uint i, uint lane) {
  uint r = NONE; float4 c = float4(0,0,0,0);
  if (inside) { c = pixel(i); c.a = lightWeight(c,1e-8); if (c.a > 1e-8) r = parent(i); else c = float4(0,0,0,0); }
  runRoot[lane] = r; runSum[lane] = c;
  GroupMemoryBarrierWithGroupSync();
  runHead[lane] = lane == 0 || runRoot[lane] != runRoot[max(int(lane)-1,0)] ? 1 : 0;
  GroupMemoryBarrierWithGroupSync();
  for (uint offset = 1; offset < 256; offset *= 2) {
    float4 value = runSum[lane];
    uint head = runHead[lane];
    if (lane >= offset && head == 0) { value += runSum[lane-offset]; head |= runHead[lane-offset]; }
    GroupMemoryBarrierWithGroupSync();
    runSum[lane] = value; runHead[lane] = head;
    GroupMemoryBarrierWithGroupSync();
  }
  if (r != NONE && (lane == 255 || runRoot[lane] != runRoot[min(lane+1,255u)])) {
    float4 value = runSum[lane];
    uint address = statsOffset + 16*r;
    add(address,value.r); add(address+4,value.g); add(address+8,value.b); add(address+12,value.a);
  }
}
// Indirect group counts (uint3) for round r's proposals at r, for its flatten and
// aggregation at r + 1.
// Guarded reads never share a dispatch with a writer of the same control word.
uint active(uint round) { return storage.Load(controlOffset + 12*round); }
void setActive(uint round, uint3 counts) {
  uint address = controlOffset + 12*round;
  atomicWrite(address, counts.x);
  atomicWrite(address + 4, counts.y);
  atomicWrite(address + 8, counts.z);
}
// Phase = step | round << 4. Steps: 1 tile labels, 2 border joins, 3 flatten and
// clear statistics, 4 aggregate, 5/6 nearest-neighbor proposals, 7 attach,
// 10/11 flatten/aggregate after an attaching round, 8 output.
[numthreads(16,16,1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex) {
  uint step = phase & 15, round = phase >> 4;
  // Backends without indirect dispatch still launch converged passes: return
  // uniformly per dispatch.
  [branch] if (step >= 5 && step <= 7 && round > 0) {
    if (active(round) == 0) return;
  }
  [branch] if (step == 10 || step == 11) {
    if (active(round + 1) == 0) return;
  }
  uint x = group.x*16 + local.x, y = group.y*16 + local.y;
  bool inside = x < width && y < height;
  uint i = y*width + x;
  if (step == 1) {
    tileParent[lane] = lane;
    GroupMemoryBarrierWithGroupSync();
    if (inside) for (uint k = 0; k < 4; ++k) {
      int lx = int(local.x) + BACKWARD[k].x, ly = int(local.y) + BACKWARD[k].y;
      if (lx < 0 || ly < 0 || lx > 15 || int(x) + BACKWARD[k].x >= int(width)) continue;
      uint j = uint(int(y) + BACKWARD[k].y)*width + uint(int(x) + BACKWARD[k].x);
      if (connects(i, j)) joinTile(lane, uint(ly)*16 + uint(lx));
    }
    GroupMemoryBarrierWithGroupSync();
    uint tileRoot = findTile(lane);
    if (group.x == 0 && group.y == 0 && lane <= 64)
      setActive(lane, lane == 0 ? uint3((width+15)/16, (height+15)/16, 1) : uint3(0,0,1));
    if (!inside) return;
    storage.Store(parentOffset + 4*i, (group.y*16 + tileRoot/16)*width + group.x*16 + tileRoot%16);
    return;
  }
  if (step == 4 || step == 11) { aggregate(inside, i, lane); return; }
  if (!inside) return;
  if (step == 2) {
    for (uint k = 0; k < 4; ++k) {
      int nx = int(x) + BACKWARD[k].x, ny = int(y) + BACKWARD[k].y;
      if (nx < 0 || ny < 0 || nx >= int(width)) continue;
      if (uint(nx)/16 == x/16 && uint(ny)/16 == y/16) continue;
      uint j = uint(ny)*width + uint(nx);
      if (connects(i, j)) join(i, j);
    }
    return;
  }
  if (step == 3 || step == 10) {
    atomicWrite(parentOffset + 4*i, root(i));
    storage.Store4(statsOffset + 16*i, uint4(0,0,0,0));
    storage.Store(distanceOffset + 4*i, NONE);
    storage.Store(neighborOffset + 4*i, NONE);
    return;
  }
  if (step == 5 || step == 6) {
    uint r = parent(i);
    if (lightWeight(pixel(i),1e-8) <= 1e-8 || sum(r).a >= minimumArea) return;
    float3 c = mean(r);
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
      int nx = int(x) + dx, ny = int(y) + dy;
      if (nx < 0 || ny < 0 || nx >= int(width) || ny >= int(height)) continue;
      uint j = uint(ny)*width + uint(nx);
      if (lightWeight(pixel(j),1e-8) <= 1e-8) continue;
      uint n = parent(j);
      if (n == r) continue;
      float3 delta = c - mean(n);
      uint distance = asuint(dot(delta,delta)), ignored;
      if (step == 5) storage.InterlockedMin(distanceOffset + 4*r, distance, ignored);
      else if (distance == storage.Load(distanceOffset + 4*r))
        storage.InterlockedMin(neighborOffset + 4*r, n, ignored);
    }
    return;
  }
  if (step == 7) {
    // Proposals are frozen. Symmetric nearest-neighbor distance + index ties
    // permits only mutual two-cycles; break those toward the smaller index.
    if (parent(i) != i || sum(i).a >= minimumArea) return;
    uint n = storage.Load(neighborOffset + 4*i);
    if (n == NONE || n == i) return;
    uint back = storage.Load(neighborOffset + 4*n);
    if (sum(n).a < minimumArea && back == i && i < n) return;
    storage.Store(parentOffset + 4*i, n);
    setActive(round+1, uint3((width+15)/16, (height+15)/16, 1));
    return;
  }
  float4 original = pixel(i), s = sum(parent(i));
  uint outputStyle = outputMode & 255;
  float weight = lightWeight(original,1e-8);
  float4 result = (outputMode & 256) != 0 ? original : float4(s.rgb/max(s.a,1e-8)*weight, original.a);
  if (outputStyle != 0) {
    bool edge = false;
    int radius = int(ceil(outlineWidth*.5));
    for (int d = 1; d <= radius; ++d) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
      if (dx == 0 && dy == 0) continue;
      int nx = int(x) + dx*d, ny = int(y) + dy*d;
      if (nx < 0 || ny < 0 || nx >= int(width) || ny >= int(height)) { edge = true; continue; }
      uint j = uint(ny)*width + uint(nx);
      edge = edge || parent(j) != parent(i) || lightWeight(pixel(j),1e-8) <= 1e-8;
    }
    float coverage = edge ? min(1.0,outlineWidth)*original.a*outlineA : 0;
    if (outputStyle == 1) result = float4(outlineR,outlineG,outlineB,1)*coverage;
    else result = float4(float3(outlineR,outlineG,outlineB)*coverage + result.rgb*(1-coverage/max(original.a,1e-8)), original.a);
  }
  if (weight <= 1e-8) result = 0;
  uint address = outputOffset + (outputBottomUp != 0 ? height-1-y : y)*pitch + x*8;
  storage.Store2(address, uint2(f32tof16(result.r) | (f32tof16(result.g) << 16),
    f32tof16(result.b) | (f32tof16(result.a) << 16)));
}
