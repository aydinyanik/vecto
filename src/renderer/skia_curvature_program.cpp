#include "skia_curvature_program.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <list>
#include <mutex>
#include <string>

namespace vecto::renderer::detail {
namespace {
const char* common = R"(
uniform shader tree, segments, endpointHits, intervalBlockers;
uniform int edgeCount, nodeCount, rayCount, cacheBins, useEndpoints, mode, side, sources;
uniform float distanceLimit, bias, falloff, threshold, band;
uniform float2 strengths, directions[64];
uniform float3 transformX, transformY;
float2 address(float i) { return float2(mod(i, 4096) + 0.5, floor(i / 4096) + 0.5); }
// Image children return half4 on some backends. Lossless byte transport avoids
// half-precision coordinates, blocker indices and intersection distances.
float unpack(half4 value) {
  float4 b = floor(float4(value) * 255 + 0.5);
  float exponent = mod(b.w, 128) * 2 + floor(b.z / 128);
  float mantissa = (mod(b.z, 128) * 65536 + b.y * 256 + b.x) / 8388608;
  return (b.w < 128 ? 1 : -1) * (exponent == 0 ? mantissa : 1 + mantissa)
      * exp2(exponent == 0 ? -126 : exponent - 127);
}
float4 pack(float value) {
  if (value == 0) return float4(0);
  float exponent = floor(log2(abs(value)));
  float mantissa = floor((abs(value) * exp2(-exponent) - 1) * 8388608 + 0.5);
  if (mantissa >= 8388608) { exponent += 1; mantissa = 0; }
  float e = exponent + 127;
  return float4(mod(mantissa, 256), mod(floor(mantissa / 256), 256),
      floor(mantissa / 65536) + mod(e, 2) * 128, floor(e / 2) + (value < 0 ? 128 : 0)) / 255;
}
float cross2(float2 a, float2 b) { return a.x * b.y - a.y * b.x; }
float erfApprox(float x) {
  float t = 1 / (1 + 0.3275911 * abs(x));
  return sign(x) * (1 - (((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t
      - 0.284496736) * t + 0.254829592) * t) * exp(-x * x));
}
bool allowed(int edge) { return isSource(edge) ? sources != 1 : sources != 0; }
float2 rayDirection(float2 tangent, int ray) {
  float2 v = directionAt(ray);
  return float2(tangent.y, -tangent.x) * v.x + tangent * v.y;
}
// A single signed ray traverses both hemispheres, retaining independent hits.
float2 visibility(float2 p, float2 d, float reach, int source) {
  float2 closest = float2(reach);
  float2 inverse = float2(abs(d.x) < 1e-15 ? 1e30 : 1 / d.x, abs(d.y) < 1e-15 ? 1e30 : 1 / d.y);
  int node = 0;
  for (int step = 0; step < NODE_CAPACITY; ++step) {
    if (node >= nodeCount) break;
    float4 box = nodeBox(node), link = nodeLink(node);
    float2 first = (box.xy - p) * inverse, last = (box.zw - p) * inverse;
    float2 low = min(first, last), high = max(first, last);
    if (min(min(high.x, high.y), closest.x) < max(max(low.x, low.y), -closest.y)) {
      node = int(link.x); continue;
    }
    ++node;
    int edge = int(link.y);
    if (link.z < 0.5 || edge == source || !allowed(edge)) continue;
    float4 ab = edgeAt(edge);
    float2 e = ab.zw - ab.xy;
    float denominator = cross2(d, e);
    if (denominator >= -1e-8) continue;
    float2 delta = ab.xy - p;
    float hit = cross2(delta, e) / denominator, u = cross2(delta, d) / denominator;
    if (u < 0 || u > 1) continue;
    if (hit > bias) closest.x = min(closest.x, hit);
    if (hit < -bias) closest.y = min(closest.y, -hit);
  }
  return closest;
}
// Hit distance and segment coordinate are affine over this source interval.
// Certify all validity ranges and endpoint winners, otherwise trace per pixel.
float2 certify(int source, int bin, float2 d) {
  float4 ab = edgeAt(source);
  float2 e = ab.zw - ab.xy;
  float lengthE = length(e), inset = min(0.001, lengthE * 0.25);
  float2 tangent = e / lengthE;
  float margin = max(0.001, lengthE * 1e-6);
  float low = max(inset, lengthE * float(bin) / float(cacheBins) - margin);
  float high = min(lengthE - inset, lengthE * float(bin + 1) / float(cacheBins) + margin);
  float2 p = ab.xy + tangent * low, q = ab.xy + tangent * high;
  float2 nearP = float2(1e20), nearQ = float2(1e20), idP = float2(-1), idQ = float2(-1);
  for (int i = 0; i < EDGE_CAPACITY; ++i) {
    if (i >= edgeCount) break;
    if (i == source || !allowed(i)) continue;
    float4 target = edgeAt(i);
    float2 edge = target.zw - target.xy;
    float denominator = cross2(d, edge);
    if (denominator >= -1e-8) continue;
    float2 deltaP = target.xy - p, deltaQ = target.xy - q;
    float u = cross2(deltaP, d) / denominator, v = cross2(deltaQ, d) / denominator;
    float minU = min(u, v), maxU = max(u, v);
    if (maxU < 0 || minU > 1) continue;
    if (minU <= 1e-5 || maxU >= 1 - 1e-5) return float2(-2);
    float t = cross2(deltaP, edge) / denominator, s = cross2(deltaQ, edge) / denominator;
    float minT = min(t, s), maxT = max(t, s);
    if (minT <= bias + 0.001 && maxT >= -bias - 0.001) return float2(-2);
    if (minT > bias) {
      if (t < nearP.x) { nearP.x = t; idP.x = float(i); }
      if (s < nearQ.x) { nearQ.x = s; idQ.x = float(i); }
    }
    if (maxT < -bias) {
      if (-t < nearP.y) { nearP.y = -t; idP.y = float(i); }
      if (-s < nearQ.y) { nearQ.y = -s; idQ.y = float(i); }
    }
  }
  return all(equal(idP, idQ)) ? idP : float2(-2);
}
float blockerHit(float2 p, float2 d, int blocker, float reach, bool inverted) {
  if (blocker < 0) return reach;
  float4 ab = edgeAt(blocker);
  float2 edge = ab.zw - ab.xy;
  float hit = cross2(ab.xy - p, edge) / cross2(d, edge);
  return min(reach, inverted ? -hit : hit);
}
float2 response(float offset2, float2 hits) {
  float2 value = max(float2(0), 1 - sqrt(float2(offset2) + hits * hits) / distanceLimit);
  return falloff == 1 ? value : pow(value, float2(falloff));
}
float2 surfaceAo(float2 p) {
  float sigma = max(0.5, distanceLimit * 0.5), root = sigma * sqrt(2.0), weights = 0;
  float2 sum = float2(0);
  for (int edge = 0; edge < EDGE_CAPACITY; ++edge) {
    if (edge >= edgeCount) break;
    if (!isSource(edge)) continue;
    float4 ab = edgeAt(edge);
    float2 e = ab.zw - ab.xy;
    float lengthE = length(e);
    if (lengthE <= 0) continue;
    float2 tangent = e / lengthE, normal = float2(tangent.y, -tangent.x), delta = p - ab.xy;
    float along = dot(delta, tangent), perpendicular = dot(delta, normal);
    float inset = min(0.001, lengthE * 0.25);
    float2 q = ab.xy + tangent * clamp(along, inset, lengthE - inset);
    float offset2 = dot(p - q, p - q);
    float weight = max(0.0, exp(-0.5 * perpendicular * perpendicular / (sigma * sigma)) *
        (erfApprox((lengthE - along) / root) + erfApprox(along / root)));
    weights += weight;
    if (weight < 1e-5 || offset2 >= distanceLimit * distanceLimit) continue;
    float reach = sqrt(max(0.0, distanceLimit * distanceLimit - offset2));
    float2 value = float2(0);
    if (useEndpoints != 0 && (along <= inset || along >= lengthE - inset)) {
      int row = 2 * edge + (along <= inset ? 0 : 1);
      for (int ray = 0; ray < 64; ++ray) {
        if (ray >= rayCount) break;
        float index = float((row * rayCount + ray) * 2);
        float2 hits = min(float2(unpack(endpointHits.eval(address(index))),
            unpack(endpointHits.eval(address(index + 1)))), float2(reach));
        value += response(offset2, hits);
      }
    } else {
      int bin = int(clamp(along / lengthE * float(cacheBins), 0.0, max(float(cacheBins - 1), 0.0)));
      for (int ray = 0; ray < 64; ++ray) {
        if (ray >= rayCount) break;
        float2 d = rayDirection(tangent, ray), blockers = float2(-2);
        if (cacheBins > 0) {
          float index = float(((edge * cacheBins + bin) * rayCount + ray) * 2);
          blockers = float2(unpack(intervalBlockers.eval(address(index))),
              unpack(intervalBlockers.eval(address(index + 1))));
        }
        float2 hits;
        if (blockers.x != -2) hits = float2(blockerHit(q, d, int(blockers.x), reach, false),
            blockerHit(q, d, int(blockers.y), reach, true));
        else hits = visibility(q, d, reach, edge);
        value += response(offset2, hits);
      }
    }
    sum += weight * value / float(rayCount);
  }
  float2 value = clamp((sum / max(weights, 1e-20) - threshold) / (1 - threshold), 0, 1);
  return clamp(value * strengths, 0, 1);
}
)";

const char* shade_main = R"(
float4 main(float2 pixel) {
  if (distanceLimit <= bias || threshold >= 1) return float4(0, 0, 0, 1);
  float3 position = float3(pixel, 1);
  float2 p = float2(dot(transformX, position), dot(transformY, position));
  float nearest = distanceLimit * distanceLimit, winding = 0;
  bool found = false;
  for (int edge = 0; edge < EDGE_CAPACITY; ++edge) {
    if (edge >= edgeCount) break;
    if (!isSource(edge)) continue;
    float4 ab = edgeAt(edge);
    float2 e = ab.zw - ab.xy;
    float2 delta = p - ab.xy - e * clamp(dot(p - ab.xy, e) / dot(e, e), 0, 1);
    float dd = dot(delta, delta);
    if (dd <= nearest) { nearest = dd; found = true; }
    if ((ab.y > p.y) != (ab.w > p.y))
      if (p.x < (ab.z - ab.x) * (p.y - ab.y) / (ab.w - ab.y) + ab.x) winding += ab.w > ab.y ? 1 : -1;
  }
  if (!found) return float4(0, 0, 0, 1);
  float signedDistance = (winding != 0 ? 1 : -1) * sqrt(nearest);
  float weight = side == 0 ? clamp(0.5 + signedDistance / band, 0, 1)
      : side == 1 ? clamp(0.5 - signedDistance / band, 0, 1) : 1;
  if (weight <= 0) return float4(0, 0, 0, 1);
  float2 value = surfaceAo(p) * weight;
  return float4(mode == 1 ? 0 : value.x, mode == 0 ? 0 : value.y, 0, 1);
})";

std::string cache_main(bool intervals) {
  return std::string(R"(
float4 main(float2 pixel) {
  int texel = int(floor(pixel.y)) * 4096 + int(floor(pixel.x));
  int sample = texel / 2, component = texel - sample * 2;
  int ray = sample - (sample / rayCount) * rayCount, row = sample / rayCount;
  int count = )") + (intervals ? "cacheBins" : "2") + R"(;
  int source = row / count, index = row - source * count;
  if (source >= edgeCount || !isSource(source)) return pack(-1);
  float4 ab = edgeAt(source);
  float2 e = ab.zw - ab.xy;
  float lengthE = length(e), inset = min(0.001, lengthE * 0.25);
  float2 tangent = e / lengthE, d = rayDirection(tangent, ray);
  float2 value = )" + (intervals ? "certify(source, index, d)" :
      "visibility(ab.xy + tangent * (index == 0 ? inset : lengthE - inset), d, 1e20, source)") + R"(;
  return pack(component == 0 ? value.x : value.y);
})";
}

void replace(std::string& text, const std::string& token, std::size_t value) {
  const auto replacement = std::to_string(value);
  for (std::size_t pos = 0; (pos = text.find(token, pos)) != std::string::npos; pos += replacement.size())
    text.replace(pos, token.size(), replacement);
}
// Runtime effects use ES2 indexing rules. Balanced constant-index selectors keep
// geometry in uniforms without relying on private Skia language-version APIs.
std::string indexed_value(const std::string& array, std::size_t begin, std::size_t end) {
  if (end - begin == 1) return array + "[" + std::to_string(begin) + "]";
  const auto middle = (begin + end) / 2;
  return "(i < " + std::to_string(middle) + " ? " + indexed_value(array, begin, middle) + " : " +
      indexed_value(array, middle, end) + ")";
}
std::string accessor(const std::string& type, const std::string& name,
                     const std::string& array, std::size_t count) {
  return type + " " + name + "(int i) { return " + indexed_value(array, 0, count) + "; }\n";
}
std::string geometry_source(bool uniforms, std::size_t edges, std::size_t nodes) {
  if (uniforms) return std::string(R"(
uniform float4 edges[EDGE_CAPACITY], boxes[NODE_CAPACITY], links[NODE_CAPACITY];
uniform float flags[EDGE_CAPACITY];
)") + accessor("float4", "edgeAt", "edges", edges) + accessor("float4", "nodeBox", "boxes", nodes) +
      accessor("float4", "nodeLink", "links", nodes) + accessor("float", "sourceFlag", "flags", edges) +
      "bool isSource(int i) { return sourceFlag(i) > 0.5; }\n";
  return R"(
float4 edgeAt(int i) {
  float index = float(i * 5);
  return float4(unpack(segments.eval(address(index))), unpack(segments.eval(address(index + 1))),
      unpack(segments.eval(address(index + 2))), unpack(segments.eval(address(index + 3))));
}
bool isSource(int i) { return unpack(segments.eval(address(float(i * 5 + 4)))) > 0.5; }
float4 nodeBox(int i) {
  float index = float(i * 8);
  return float4(unpack(tree.eval(address(index))), unpack(tree.eval(address(index + 1))),
      unpack(tree.eval(address(index + 2))), unpack(tree.eval(address(index + 3))));
}
float4 nodeLink(int i) {
  float index = float(i * 8 + 4);
  return float4(unpack(tree.eval(address(index))), unpack(tree.eval(address(index + 1))),
      unpack(tree.eval(address(index + 2))), unpack(tree.eval(address(index + 3))));
}
)";
}
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Curvature AO shader: %s\n", result.errorText.c_str());
  return result.effect;
}
}  // namespace

std::shared_ptr<const CurvaturePrograms> curvature_programs(std::size_t edges, std::size_t nodes) {
  const auto edge_capacity = std::max(std::size_t(64), std::bit_ceil(edges));
  const auto node_capacity = std::max(std::size_t(128), std::bit_ceil(nodes));
  static std::mutex mutex;
  static std::list<std::shared_ptr<const CurvaturePrograms>> cache;
  const std::scoped_lock lock(mutex);
  for (auto it = cache.begin(); it != cache.end(); ++it) if ((*it)->edges == edge_capacity && (*it)->nodes == node_capacity) {
    const auto result = *it; cache.splice(cache.begin(), cache, it); return result;
  }
  auto result = std::make_shared<CurvaturePrograms>();
  result->edges = edge_capacity; result->nodes = node_capacity;
  result->uniform_geometry = edge_capacity <= 128;
  // Definitions precede users. The data decoders precede the texture-backed geometry accessors.
  std::string source(common);
  source.insert(source.find("bool allowed"), geometry_source(result->uniform_geometry, edge_capacity, node_capacity) +
      accessor("float2", "directionAt", "directions", 64));
  replace(source, "EDGE_CAPACITY", edge_capacity); replace(source, "NODE_CAPACITY", node_capacity);
  auto shade = source + shade_main;
  replace(shade, "EDGE_CAPACITY", edge_capacity);
  result->shade = compile(shade);
  result->endpoints = compile(source + cache_main(false));
  result->intervals = compile(source + cache_main(true));
  if (!result->shade || !result->endpoints || !result->intervals) return {};
  if (cache.size() >= 12) cache.pop_back();
  cache.push_front(result);
  return result;
}
}  // namespace vecto::renderer::detail
