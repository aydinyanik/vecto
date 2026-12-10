#include "skia_light_spread.hpp"
#include "skia_light_alpha_sksl.hpp"

#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/morphology.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>
#include <numbers>
#include <string>

namespace vecto::renderer::detail {
namespace {

// Levels down to one texel of the largest raster the effect stack can make: a view-windowed
// raster follows the canvas past 4096 per side, a Material texture the GPU's surface limit.
constexpr int kLevels = 15;
static_assert(std::tuple_size_v<decltype(MorphologyPyramid::levels)> == kLevels+1);

sk_sp<SkRuntimeEffect> compile_spread(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Morphology neighborhood shader: %s\n", result.errorText.c_str());
  return result.effect;
}

sk_sp<SkShader> nearest(const sk_sp<SkImage>& image) {
  return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                           SkSamplingOptions(SkFilterMode::kNearest));
}

const std::string combine_source = R"(
  uniform int erode;
  uniform int alphaOnly;
  float4 combine(float4 a, float4 b) {
    if (alphaOnly != 0) return (erode != 0 ? b.a < a.a : b.a > a.a) ? b : a;
    return erode != 0 ? min(a,b) : max(a,b);
  }
  bool improves(float4 candidate, float4 best) {
    if (alphaOnly != 0) return erode != 0 ? candidate.a < best.a : candidate.a > best.a;
    return erode != 0 ? any(lessThan(candidate,best)) : any(greaterThan(candidate,best));
  }
)";

// Shape, Light Spread, Smooth, rotation and Aspect are compile-time constants, so
// each variant carries only the traversal it runs (fewer registers, higher occupancy).
std::string neighborhood_source(core::MorphologyNeighborhood shape, bool light, bool smooth, bool rotatable,
    bool aspect, bool banded, bool fringed) {
  std::string source = std::string(kLightAlphaSksl) + combine_source + R"(
    uniform shader radius;
    uniform float2 dimensions;
    uniform int rootLevel;
    uniform float rootSize;
    uniform shader angleMap;
    uniform float period;
    uniform float angleSteps;
    uniform shader aspectMap;
    uniform float aspectSteps;
    uniform shader source;
    uniform shader falloffMap;
    uniform shader fringeMap;
    uniform shader rings;
    uniform float ringCount;
  )";
  // Named shape constants keep the SkSL in step with MorphologyNeighborhood.
  for (std::size_t i = 0; i < core::morphology_neighborhood_names.size(); ++i) {
    std::string name = "k";
    bool upper = true;
    for (const char c : core::morphology_neighborhood_names[i]) {
      if (c == '_') { upper = true; continue; }
      name += upper ? char(c-'a'+'A') : c;
      upper = false;
    }
    source += "const int " + name + " = " + std::to_string(i) + ";\n";
  }
  source += "const int shape = " + std::to_string(int(shape)) + ";\n";
  source += "const int lightSpread = " + std::to_string(int(light)) + ";\n";
  source += "const int smoothEdges = " + std::to_string(int(smooth)) + ";\n";
  source += "const int rotatable = " + std::to_string(int(rotatable)) + ";\n";
  source += "const int aspectEnabled = " + std::to_string(int(aspect)) + ";\n";
  source += "const int banded = " + std::to_string(int(banded)) + ";\n";
  // Fringe resolves red, green, blue and alpha (the largest footprint) separately.
  source += "const int kChannels = " + std::to_string(fringed ? 4 : 1) + ";\n";
  // Footprint slots: radius low/high x angle low/high (x aspect low/high).
  source += "const int kSlots = " + std::to_string(aspect ? 8 : 4) + ";\n";
  source += "const int kLevels = " + std::to_string(kLevels) + ";\n";
  for (int level = 0; level <= kLevels; ++level)
    source += "uniform shader mip" + std::to_string(level) + ";\n";
  source += R"(
    float4 extremum(int level, float2 p) {
      float4 value = float4(0);
      if (level == 0) value = mip0.eval(p);
  )";
  for (int level = 1; level <= kLevels; ++level)
    source += "else if (level == " + std::to_string(level) + ") value = mip" +
        std::to_string(level) + ".eval(p);\n";
  source += R"(
      return value;
    }
    bool polygon() {
      return shape == kSquare || shape == kOctagon || shape == kDodecagon || shape == kDiamond || shape == kHexagon;
    }
    bool armShape() {
      return shape == kCross || shape == kDiagonalCross || shape == kAsterisk || shape == kHorizontal || shape == kVertical;
    }
    // Aspect scales the footprint frame by sc (one component below 1); offsets
    // divide by it to reach the unscaled footprint.
    float2 unscale(float2 v, float2 sc) { return aspectEnabled != 0 ? v/sc : v; }
    // All unscaled footprints fit [-r,r]^2.
    float metric(float2 d) {
      if (shape == kCircle) return length(d);
      if (shape == kOctagon) return max(max(d.x,d.y), (d.x+d.y)*.707106781186548);
      if (shape == kDodecagon) return max(max(d.x,d.y), max(.866025403784439*d.x+.5*d.y, .5*d.x+.866025403784439*d.y));
      if (shape == kDiamond) return d.x+d.y;
      if (shape == kHexagon) return max(d.y*1.154700538379252, d.x+d.y*.577350269189626);
      if (shape == kCross) return min(d.x,d.y) < .5 ? max(d.x,d.y) : 1e9;
      if (shape == kHorizontal) return d.y < .5 ? d.x : 1e9;
      if (shape == kVertical) return d.x < .5 ? d.y : 1e9;
      return max(d.x,d.y);
    }
    float near_distance(float2 near, float2 far) {
      // A diagonal arm intersects a box iff its absolute-coordinate intervals overlap.
      if (shape == kDiagonalCross) return max(near.x,near.y) <= min(far.x,far.y) ? max(near.x,near.y) : 1e9;
      return metric(near);
    }
    float outside_distance(float2 p, float2 sc) {
      float2 edge = unscale(min(p+.5, dimensions+.5-p), sc);
      if (shape == kHexagon) return min(edge.x, edge.y*1.154700538379252);
      if (shape == kHorizontal) return edge.x;
      if (shape == kVertical) return edge.y;
      return min(edge.x,edge.y);
    }
    // Rotated footprints are tested in raster offsets d = sample-p against
    // convex pieces: polygon faces, an ellipse, or one-pixel-wide arms in the
    // footprint frame. cs rotates that frame from +x toward +y; slack keeps exact
    // integer boundaries through tiny angles and excludes pixels exactly on an
    // arm's half-pixel edge (e.g. at 30 degrees). Boxes are center c and half-extent e.
    const float kSlack = .001;
    float2 to_raster(float2 v, float2 cs) { return float2(cs.x*v.x-cs.y*v.y, cs.y*v.x+cs.x*v.y); }
    float2 to_footprint(float2 v, float2 cs) { return float2(cs.x*v.x+cs.y*v.y, -cs.y*v.x+cs.x*v.y); }
    // Face normal and its support at r = 1; z is zero past the last face.
    float3 face(int i) {
      if (shape == kSquare) return i == 0 ? float3(1,0,1) : i == 1 ? float3(0,1,1) : float3(0);
      if (shape == kOctagon) return i == 0 ? float3(1,0,1) : i == 1 ? float3(0,1,1) :
          i == 2 ? float3(.707106781,.707106781,1) : i == 3 ? float3(.707106781,-.707106781,1) : float3(0);
      if (shape == kDodecagon) return i == 0 ? float3(1,0,1) : i == 1 ? float3(0,1,1) :
          i == 2 ? float3(.866025404,.5,1) : i == 3 ? float3(.5,.866025404,1) :
          i == 4 ? float3(.866025404,-.5,1) : float3(.5,-.866025404,1);
      if (shape == kDiamond) return i == 0 ? float3(.707106781,.707106781,.707106781) :
          i == 1 ? float3(.707106781,-.707106781,.707106781) : float3(0);
      if (shape == kHexagon) return i == 0 ? float3(0,1,.866025404) : i == 1 ? float3(.866025404,.5,.866025404) :
          i == 2 ? float3(.866025404,-.5,.866025404) : float3(0);
      return float3(0);
    }
    // A face of the Aspect-scaled polygon: normal n/sc, renormalized with its support.
    float3 scaled_face(int i, float2 sc) {
      float3 f = face(i);
      if (aspectEnabled == 0 || f.z == 0) return f;
      float2 n = f.xy/sc;
      float l = length(n);
      return float3(n/l, f.z/l);
    }
    // Unit footprint support along a footprint-frame direction.
    float support(float2 n) {
      if (shape == kCircle) return length(n);
      n = abs(n);
      if (shape == kSquare) return n.x+n.y;
      if (shape == kOctagon) return max(n.x+.414213562*n.y, .414213562*n.x+n.y);
      if (shape == kDodecagon) return max(max(n.x+.267949192*n.y, .267949192*n.x+n.y), .732050808*(n.x+n.y));
      if (shape == kDiamond) return max(n.x,n.y);
      return max(n.x, .5*n.x+.866025404*n.y);
    }
    // Arm direction and half-length at r = 1; z is zero past the last arm.
    float3 arm(int i) {
      if (shape == kCross) return i == 0 ? float3(1,0,1) : i == 1 ? float3(0,1,1) : float3(0);
      if (shape == kDiagonalCross) return i == 0 ? float3(.707106781,.707106781,1.414213562) :
          i == 1 ? float3(.707106781,-.707106781,1.414213562) : float3(0);
      // Asterisk: eight equal-length arms, the Cross plus the diagonals.
      if (shape == kAsterisk) return i == 0 ? float3(1,0,1) : i == 1 ? float3(0,1,1) :
          i == 2 ? float3(.707106781,.707106781,1) : float3(.707106781,-.707106781,1);
      if (shape == kHorizontal) return i == 0 ? float3(1,0,1) : float3(0);
      return i == 0 ? float3(0,1,1) : float3(0);
    }
    // Aspect scales an arm's length, never its one-pixel width.
    float3 scaled_arm(int i, float2 sc) {
      float3 a = arm(i);
      if (aspectEnabled == 0 || a.z == 0) return a;
      float2 v = a.xy*sc*a.z;
      float l = length(v);
      return l > 1e-6 ? float3(v/l, l) : float3(a.xy, 1e-6);
    }
    // Raster-axis reach of the rotated footprint.
    float2 rotated_reach(float r, float2 cs, float2 sc) {
      if (!armShape()) return r*float2(support(float2(cs.x,-cs.y)*sc), support(float2(cs.y,cs.x)*sc));
      float2 reach = float2(0);
      for (int i = 0; i < 4; ++i) {
        float3 a = scaled_arm(i,sc);
        if (a.z == 0) break;
        float2 along = to_raster(a.xy,cs);
        reach = max(reach, r*a.z*abs(along)+.5*abs(float2(along.y,along.x)));
      }
      return reach;
    }
    // A rotated Aspect circle is an ellipse: the unit-disk frame q = sc^-1 R^-1 d
    // maps a box to a parallelogram. Separating axes of a disk and a parallelogram
    // are its two edge normals and the direction of its nearest corner.
    bool ellipse_hits(float2 c, float2 e, float r, float2 cs, float2 sc) {
      float2 q = to_footprint(c,cs)/sc, u = to_footprint(float2(e.x,0),cs)/sc, v = to_footprint(float2(0,e.y),cs)/sc;
      float reach = r+kSlack;
      float2 nu = float2(-u.y,u.x), nv = float2(-v.y,v.x);
      if (dot(nu,nu) > 0 && abs(dot(q,nu))-abs(dot(v,nu)) > reach*length(nu)) return false;
      if (dot(nv,nv) > 0 && abs(dot(q,nv))-abs(dot(u,nv)) > reach*length(nv)) return false;
      float2 k0 = q+u+v, k1 = q+u-v, k2 = q-u+v, k3 = q-u-v;
      float2 nearest = k0;
      if (dot(k1,k1) < dot(nearest,nearest)) nearest = k1;
      if (dot(k2,k2) < dot(nearest,nearest)) nearest = k2;
      if (dot(k3,k3) < dot(nearest,nearest)) nearest = k3;
      float l = length(nearest);
      if (l == 0) return true;
      float2 axis = nearest/l;
      return min(min(dot(k0,axis),dot(k1,axis)),min(dot(k2,axis),dot(k3,axis))) <= reach;
    }
    bool ellipse_contains(float2 c, float2 e, float r, float2 cs, float2 sc) {
      float2 q = to_footprint(c,cs)/sc, u = to_footprint(float2(e.x,0),cs)/sc, v = to_footprint(float2(0,e.y),cs)/sc;
      float reach = (r+kSlack)*(r+kSlack);
      float2 k0 = q+u+v, k1 = q+u-v, k2 = q-u+v, k3 = q-u-v;
      return max(max(dot(k0,k0),dot(k1,k1)),max(dot(k2,k2),dot(k3,k3))) <= reach;
    }
    // Separating-axis test; exact for a single pixel, conservative for blocks.
    bool rotated_hits(float2 c, float2 e, float r, float2 cs, float2 sc) {
      if (any(greaterThan(abs(c)-e, rotated_reach(r,cs,sc)+kSlack))) return false;
      if (shape == kCircle) return ellipse_hits(c,e,r,cs,sc);
      if (polygon()) {
        for (int i = 0; i < 6; ++i) {
          float3 f = scaled_face(i,sc);
          if (f.z == 0) break;
          float2 m = to_raster(f.xy,cs);
          if (abs(dot(c,m))-dot(e,abs(m)) > r*f.z+kSlack) return false;
        }
        return true;
      }
      for (int i = 0; i < 4; ++i) {
        float3 a = scaled_arm(i,sc);
        if (a.z == 0) break;
        float2 along = to_raster(a.xy,cs), across = float2(-along.y,along.x);
        if (abs(dot(c,along))-dot(e,abs(along)) <= r*a.z+kSlack &&
            abs(dot(c,across))-dot(e,abs(across)) < .5-kSlack) return true;
      }
      return false;
    }
    // Every corner inside one convex piece.
    bool rotated_contains(float2 c, float2 e, float r, float2 cs, float2 sc) {
      if (shape == kCircle) return ellipse_contains(c,e,r,cs,sc);
      if (polygon()) {
        for (int i = 0; i < 6; ++i) {
          float3 f = scaled_face(i,sc);
          if (f.z == 0) break;
          float2 m = to_raster(f.xy,cs);
          if (abs(dot(c,m))+dot(e,abs(m)) > r*f.z+kSlack) return false;
        }
        return true;
      }
      for (int i = 0; i < 4; ++i) {
        float3 a = scaled_arm(i,sc);
        if (a.z == 0) break;
        float2 along = to_raster(a.xy,cs), across = float2(-along.y,along.x);
        if (abs(dot(c,along))+dot(e,abs(along)) <= r*a.z+kSlack &&
            abs(dot(c,across))+dot(e,abs(across)) < .5-kSlack) return true;
      }
      return false;
    }
    // Banded light (Falloff rings, Fringe channels) in one traversal. A footprint's
    // gauge g is 1 on its boundary at r = 1; band j covers g/R in [j/K, (j+1)/K).
    // rings holds each band's response (red) and the largest response from that
    // band outward (green); Falloff f mixes a response toward 1.
    float ring_weight(float band, float falloff, bool outward) {
      float2 response = rings.eval(float2(band+.5,.5)).rg;
      return 1-falloff*(1-(outward ? response.g : response.r));
    }
    float band_of(float g, float radius) { return min(floor(g/radius*ringCount), ringCount-1); }
    // Fringe scales red up, blue down; alpha follows the largest footprint.
    float channel_scale(int channel, float fringe) {
      return channel == 0 ? 1+fringe : channel == 1 ? 1 : channel == 2 ? 1-fringe : 1+abs(fringe);
    }
    float gauge(float2 d, float2 cs, float2 sc) {
      if (shape == kCircle) return length(to_footprint(d,cs)/sc);
      float g = 0;
      for (int i = 0; i < 6; ++i) {
        float3 f = scaled_face(i,sc);
        if (f.z == 0) break;
        g = max(g, abs(dot(d,to_raster(f.xy,cs)))/f.z);
      }
      return g;
    }
    // Takes the block for every channel lying wholly in one band of its footprint
    // and returns whether a straddling channel could still improve best.
    bool banded_block(float2 center, float2 extent, float2 near, float2 far, float4 block, float r,
        float2 cs, float2 sc, bool turned, float2 light, inout float4 best) {
      float gNear = 0, gFar = 0;
      if (turned) {
        // Convex gauges peak at a corner; subadditivity bounds the minimum.
        float2 across = float2(extent.x,-extent.y);
        gFar = max(max(gauge(center+extent,cs,sc), gauge(center-extent,cs,sc)),
            max(gauge(center+across,cs,sc), gauge(center-across,cs,sc)));
        gNear = max(gauge(center,cs,sc)-max(gauge(extent,cs,sc), gauge(across,cs,sc)), 0);
      } else {
        // Axis-symmetric footprints are monotone in |x| and |y|.
        gFar = gauge(far,cs,sc);
        gNear = gauge(near,cs,sc);
      }
      float4 take = float4(0);
      bool split = false;
      for (int c = 0; c < kChannels; ++c) {
        float radius = r*channel_scale(c,light.y);
        if (radius <= 0 || gNear > radius+kSlack) continue;
        float band = band_of(gNear,radius);
        if (gFar <= radius+kSlack && band_of(gFar,radius) == band) {
          float w = ring_weight(band,light.x,false);
          if (kChannels == 1) take = block*w;
          else take[c] = block[c]*w;
        } else {
          float bound = ring_weight(band,light.x,true);
          if (kChannels == 1) split = split || improves(block*bound,best);
          else split = split || block[c]*bound > best[c];
        }
      }
      best = combine(best,take);
      return split;
    }
    float4 arm_candidate(float4 texel, float position, float length, float2 light) {
      float4 take = float4(0);
      for (int c = 0; c < kChannels; ++c) {
        float radius = length*channel_scale(c,light.y);
        if (radius <= 0 || position > radius+kSlack) continue;
        float w = ring_weight(band_of(position,radius),light.x,false);
        if (kChannels == 1) take = texel*w;
        else take[c] = texel[c]*w;
      }
      return take;
    }
    float4 finish(float4 best, float4 original) {
      if (lightSpread != 0) return float4(best.a);
      // Zero-alpha light keeps its color; it has no coverage to erode.
      if (alphaOnly != 0 && erode != 0)
        best.rgb = original.a > 0 ? original.rgb*(best.a/original.a) : original.rgb;
      return lightWeight(best) > 0 ? best : float4(0);
    }
    // Up to kSlots footprints share one traversal: slot k uses radius k%2, angle
    // (k/2)%2 and aspect k/4; slots past a zero fraction stay inactive. A block
    // subdivides while any footprint still straddles it. combine is idempotent,
    // so blocks one footprint took whole may be taken again below. Results blend
    // radius first, then angle, then aspect. scales holds the low and high
    // aspect frame scales; polygon minor axes stay at least one pixel wide so
    // thin rotated footprints remain connected. The start value comes from source,
    // which may differ from the pyramid (Highlights). light carries the banded
    // variant's per-pixel Falloff and Fringe fractions.
    float4 query(float2 p, float2 radius, float2 angle, float3 fraction, float4 scales, float2 light) {
      float4 original = source.eval(p);
      float4 start = lightSpread != 0 ? float4(original.a) : original;
      float4 root = extremum(rootLevel,float2(.5))*(banded != 0 ? ring_weight(0,light.x,true) : 1);
      float outside = outside_distance(p,float2(1));
      float4 best[kSlots];
      float2 cs[kSlots];
      float2 sc[kSlots];
      float rs[kSlots];
      bool rotated[kSlots];
      bool active[kSlots];
      bool done = true;
      for (int k = 0; k < kSlots; ++k) {
        bool high = k == 1 || k == 3 || k == 5 || k == 7, turned = k == 2 || k == 3 || k == 6 || k == 7;
        bool squashed = k >= 4;
        float r = high ? radius.y : radius.x, theta = turned ? angle.y : angle.x;
        rs[k] = r;
        // Scaled axis-aligned boundaries keep exact ties through approximate GPU division.
        float limit = aspectEnabled != 0 ? r+kSlack : r;
        active[k] = (!high || fraction.x > 0) && (!turned || fraction.y > 0) && (!squashed || fraction.z > 0);
        sc[k] = aspectEnabled != 0 ? max(squashed ? scales.zw : scales.xy, float2(.499/max(r,1))) : float2(1);
        // Angles on the footprint's symmetry use the exact axis-aligned tests.
        rotated[k] = theta >= 1e-6 && period-theta >= 1e-6;
        cs[k] = rotated[k] ? float2(cos(theta),sin(theta)) : float2(1,0);
        best[k] = start;
        if (active[k] && erode != 0) {
          float edge = aspectEnabled != 0 ? outside_distance(p,sc[k]) : outside;
          // The closest transparent sample just outside the finite image.
          if (lightSpread != 0) best[k] = min(best[k], float4(clamp(outside-r,0,1)));
          else if (rotated[k] ? any(lessThanEqual(min(p+.5,dimensions+.5-p), rotated_reach(r,cs[k],sc[k])+kSlack)) :
              edge <= limit) best[k] = combine(best[k],float4(0));
        }
        if (active[k] && r != 0 && improves(root,best[k])) done = false;
      }
      float2 origin = float2(0);
      float size = rootSize;
      int level = rootLevel;
      // Stackless depth-first traversal. These bounds cover even the complete
      // 4096-square quadtree (22,369,621 nodes). A larger raster visits only the
      // blocks its footprint edges cross, far fewer than the bounds.
      // Fully covered blocks use one extremum; empty, out-of-range and weaker
      // blocks are pruned. Only blocks straddling a footprint edge subdivide.
      for (int batch = 0; batch < 4096; ++batch) {
        if (done) break;
        for (int visit = 0; visit < 8192; ++visit) {
          if (done) break;
          if (all(lessThan(origin,dimensions))) {
            float2 lo = origin+.5;
            float2 hi = min(origin+size, dimensions)-.5;
            float2 near = max(max(lo-p,p-hi),float2(0));
            float2 far = max(abs(lo-p),abs(hi-p));
            float distance = near_distance(near,far);
            float2 center = (lo+hi)*.5-p, extent = (hi-lo)*.5;
            float4 block = extremum(level,origin/size+.5);
            bool split = false;
            for (int k = 0; k < kSlots; ++k) {
              if (!active[k]) continue;
              if (banded != 0) {
                if (banded_block(center,extent,near,far,block,rs[k],cs[k],sc[k],rotated[k],light,best[k])) split = true;
                continue;
              }
              float r = rs[k], limit = aspectEnabled != 0 ? r+kSlack : r;
              float2 nearScaled = unscale(near,sc[k]), farScaled = unscale(far,sc[k]);
              float slotDistance = aspectEnabled != 0 ? near_distance(nearScaled,farScaled) : distance;
              // Integer disk boundaries must not depend on approximate GPU sqrt.
              bool intersects = lightSpread != 0 ? distance < r+1 : rotated[k] ? rotated_hits(center,extent,r,cs[k],sc[k]) :
                  shape == kCircle ? dot(nearScaled,nearScaled) <= limit*limit : slotDistance <= limit;
              if (!intersects) continue;
              float4 candidate = block;
              // A one-pixel fringe makes fractional Spread continuous without
              // thresholding away translucent coverage or small isolated marks.
              if (lightSpread != 0) {
                float fringe = max(distance-r,0);
                candidate = float4(clamp(candidate.a+(erode != 0 ? fringe : -fringe),0,1));
              }
              if (!improves(candidate,best[k])) continue;
              // A multi-pixel square cannot be wholly inside a diagonal arm.
              float farthest = shape == kDiagonalCross ? 1e9 : metric(farScaled);
              bool contained = rotated[k] ? rotated_contains(center,extent,r,cs[k],sc[k]) :
                  shape == kCircle ? dot(farScaled,farScaled) <= limit*limit : farthest <= limit;
              if (level == 0 || contained) best[k] = combine(best[k],candidate);
              else split = true;
            }
            if (split) {
              // Enter the child nearest p first: it most often holds the
              // extreme that ends the query early.
              size *= .5;
              --level;
              origin += step(origin+size,p)*size;
              continue;
            }
          }
          done = true;
          for (int k = 0; k < kSlots; ++k)
            if (active[k] && improves(root,best[k])) done = false;
          if (done) break;
          // Advance to the next sibling, ascending past exhausted parents.
          // Siblings run in an order mirrored toward p: the near column first,
          // then the near row.
          for (int parent = 0; parent <= kLevels; ++parent) {
            if (level == rootLevel) { done = true; break; }
            float2 quadrant = mod(floor(origin/size), 2);
            float2 corner = origin-quadrant*size, near = step(corner+size,p);
            float2 order = abs(quadrant-near);
            if (order.x == 0) { origin.x = corner.x+(1-quadrant.x)*size; break; }
            origin.x = corner.x+near.x*size;
            if (order.y == 0) { origin.y = corner.y+(1-quadrant.y)*size; break; }
            origin = corner;
            size *= 2;
            ++level;
          }
        }
      }
      float4 layers[kSlots/4];
      for (int j = 0; j < kSlots/4; ++j) {
        float4 result = finish(best[j*4],original);
        if (fraction.x > 0) result = mix(result,finish(best[j*4+1],original),fraction.x);
        if (fraction.y > 0) {
          float4 turned = finish(best[j*4+2],original);
          if (fraction.x > 0) turned = mix(turned,finish(best[j*4+3],original),fraction.x);
          result = mix(result,turned,fraction.y);
        }
        layers[j] = result;
      }
      return kSlots > 4 && fraction.z > 0 ? mix(layers[0],layers[kSlots/4-1],fraction.z) : layers[0];
    }
    // Thin arms skip the pyramid: walking an arm's major raster axis, each
    // column holds at most two pixels with |across| < .5, tested exactly as
    // rotated_hits tests a pixel. Decal sampling makes outside pixels
    // transparent. One walk yields both the low and the high arm length.
    void arm_scan(float2 p, float low, float high, float2 cs, float2 sc, float2 light, float4 ceiling,
        inout float4 nearBest, inout float4 farBest) {
      float h = .5-kSlack;
      float reach = banded != 0 ? channel_scale(3,light.y) : 1;
      for (int i = 0; i < 4; ++i) {
        float3 a = scaled_arm(i,sc);
        if (a.z == 0) break;
        float2 along = to_raster(a.xy,cs);
        bool xMajor = abs(along.x) >= abs(along.y);
        float2 axis = xMajor ? along : along.yx;
        if (axis.x < 0) axis = -axis;
        float shortLength = low*a.z+kSlack, longLength = high*a.z+kSlack;
        float count = floor((high*a.z*reach+kSlack)*axis.x+h*abs(axis.y));
        for (int k = 0; k < 65536; ++k) {
          float u = float(k)-count;
          if (u > count) break;
          float v = floor(u*axis.y/axis.x);
          for (int j = 0; j < 2; ++j) {
            float position = abs(u*axis.x+v*axis.y);
            if (banded != 0 && abs(v*axis.x-u*axis.y) < h) {
              float4 texel = mip0.eval(p+(xMajor ? float2(u,v) : float2(v,u)));
              farBest = combine(farBest,arm_candidate(texel,position,high*a.z,light));
              nearBest = combine(nearBest,arm_candidate(texel,position,low*a.z,light));
            } else if (abs(v*axis.x-u*axis.y) < h && position <= longLength) {
              float4 texel = mip0.eval(p+(xMajor ? float2(u,v) : float2(v,u)));
              farBest = combine(farBest,texel);
              if (position <= shortLength) nearBest = combine(nearBest,texel);
            }
            v += 1;
          }
          if (!improves(ceiling,farBest) && !improves(ceiling,nearBest)) return;
        }
      }
    }
    float4 arm_query(float2 p, float r, float theta, bool smooth, float2 sc, float2 light) {
      float2 cs = theta < 1e-6 || period-theta < 1e-6 ? float2(1,0) : float2(cos(theta),sin(theta));
      float low = smooth ? floor(r) : floor(r+.5);
      float high = smooth && r > low ? low+1 : low;
      float4 original = source.eval(p), nearBest = original, farBest = original;
      float top = banded != 0 ? ring_weight(0,light.x,true) : 1;
      arm_scan(p,low,high,cs,sc,light,combine(original,extremum(rootLevel,float2(.5))*top),nearBest,farBest);
      nearBest = finish(nearBest,original);
      return high > low ? mix(nearBest,finish(farBest,original),r-low) : nearBest;
    }
    // Footprint frame scale for a signed Aspect: positive squashes y, negative x.
    float2 aspect_scale(float aspect, float s) { return aspect > 0 ? float2(1,s) : float2(s,1); }
    float4 arm_angles(float2 p, float r, float2 angles, float fraction, float2 sc, float2 light) {
      float4 a = arm_query(p,r,angles.x,true,sc,light);
      return fraction == 0 ? a : mix(a,arm_query(p,r,angles.y,true,sc,light),fraction);
    }
    half4 main(float2 p) {
      // Interpolated GPU coordinates can land just off a pixel center. Discrete
      // footprints use exact centers so boundary samples match the raster path.
      p = floor(p)+.5;
      float distance = radius.eval(p).r;
      if (lightSpread != 0) return half4(query(p,float2(clamp(distance,0,2048)),float2(0),float3(0),float4(1),float2(0)));
      if ((distance < 0) != (erode != 0)) return half4(0);
      // Falloff strength and Fringe, as fractions, for the banded light variant.
      float2 light = banded != 0 ?
          float2(falloffMap.eval(p).r*.01, kChannels > 1 ? fringeMap.eval(p).r*.01 : 0) : float2(0);
      // A diamond can reach the opposite corner only at the sum of both axes;
      // rotated footprints may need up to twice that.
      float r = min(abs(distance),(dimensions.x+dimensions.y)*(rotatable != 0 ? 2 : 1));
      float theta = rotatable != 0 ? mod(radians(angleMap.eval(p).r),period) : 0;
      float aspect = aspectEnabled != 0 ? clamp(aspectMap.eval(p).r,-100,100) : 0;
      float s = 1-abs(aspect)*.01;
      bool arms = armShape();
      if (smoothEdges == 0) {
        float2 sc = aspect_scale(aspect,s);
        return half4(arms ? arm_query(p,r,theta,false,sc,light) :
            query(p,float2(floor(r+.5)),float2(theta),float3(0),float4(sc,sc),light));
      }
      // Adjacent sampled angles move the farthest footprint pixel by at most one;
      // adjacent aspect steps move the squashed extent by at most one pixel.
      float position = theta/period*angleSteps, index = floor(position), fraction = position-index;
      float2 angles = float2(index,index+1)*period/angleSteps;
      float4 scales = float4(1);
      float squash = 0;
      if (aspectEnabled != 0) {
        float stepPosition = s*aspectSteps, low = floor(stepPosition);
        squash = stepPosition-low;
        scales = float4(aspect_scale(aspect,low/aspectSteps), aspect_scale(aspect,min((low+1)/aspectSteps,1)));
      }
      if (!arms) return half4(query(p,float2(floor(r),floor(r)+1),angles,float3(r-floor(r),fraction,squash),scales,light));
      float4 a = arm_angles(p,r,angles,fraction,scales.xy,light);
      return half4(squash == 0 ? a : mix(a,arm_angles(p,r,angles,fraction,scales.zw,light),squash));
    }
  )";
  return source;
}

sk_sp<SkSurface> working_surface(SkSurface& target, int width, int height, SceneDrawMetrics& metrics) {
  auto result = target.makeSurface(working_surface_info(width, height));
  if (result) {
    ++metrics.effect_surface_allocations;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
        std::size_t(width)*std::size_t(height)*8U);
  } else {
    ++metrics.effect_surface_failures;
  }
  return result;
}

sk_sp<SkImage> query_image(SkSurface& target, const MorphologyPyramid& pyramid, const sk_sp<SkImage>& source,
    const sk_sp<SkShader>& radius, const NeighborhoodKernel& kernel, bool light, SceneDrawMetrics& metrics) {
  // Without an angle the footprint never rotates; the period only avoids division by zero.
  const bool aspect = bool(kernel.aspect);
  const bool banded = !light && bool(kernel.rings);
  const bool fringed = banded && bool(kernel.fringe);
  const double period = kernel.angle ? core::morphology_footprint_period(kernel.shape, aspect) : 0;
  const bool rotatable = period > 0;
  constexpr std::size_t shapes = core::morphology_neighborhood_names.size();
  static std::array<std::once_flag, 1+shapes*32> compiled;
  static std::array<sk_sp<SkRuntimeEffect>, 1+shapes*32> variants;
  const std::size_t variant = light ? 0 :
      1+((((std::size_t(kernel.shape)*2+kernel.smooth)*2+rotatable)*2+aspect)*2+banded)*2+fringed;
  std::call_once(compiled[variant], [&] {
    variants[variant] = compile_spread(neighborhood_source(kernel.shape, light, kernel.smooth, rotatable, aspect, banded, fringed));
  });
  const auto& neighborhood = variants[variant];
  const auto& input = pyramid.levels[0];
  if (!input || !source || !radius || !neighborhood) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  auto output = working_surface(target, input->width(), input->height(), metrics);
  if (!output) return nullptr;
  SkRuntimeEffectBuilder builder(neighborhood);
  for (int level = 0; level <= kLevels; ++level)
    builder.child(("mip"+std::to_string(level)).c_str()) = nearest(pyramid.levels[std::min(level, pyramid.last)]);
  builder.child("radius") = radius;
  builder.child("source") = nearest(source);
  builder.uniform("dimensions") = SkV2{float(input->width()), float(input->height())};
  builder.uniform("erode") = int(kernel.erode);
  builder.uniform("alphaOnly") = int(kernel.alpha_only);
  builder.uniform("rootLevel") = pyramid.last;
  builder.uniform("rootSize") = float(1 << pyramid.last);
  builder.child("angleMap") = kernel.angle ? kernel.angle : SkShaders::Color(SK_ColorBLACK);
  builder.uniform("period") = float(period > 0 ? period*std::numbers::pi/180 : 1);
  builder.uniform("angleSteps") = float(std::max(1, kernel.angle_steps));
  builder.child("aspectMap") = kernel.aspect ? kernel.aspect : SkShaders::Color(SK_ColorBLACK);
  builder.uniform("aspectSteps") = float(std::max(1, kernel.aspect_steps));
  builder.child("falloffMap") = kernel.falloff ? kernel.falloff : SkShaders::Color(SK_ColorBLACK);
  builder.child("fringeMap") = kernel.fringe ? kernel.fringe : SkShaders::Color(SK_ColorBLACK);
  builder.child("rings") = banded ? kernel.rings->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kNearest)) : SkShaders::Color(SK_ColorWHITE);
  builder.uniform("ringCount") = float(banded ? kernel.rings->width() : 1);
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  if (!paint.getShader()) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  output->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  auto result = output->makeImageSnapshot();
  if (!result) ++metrics.effect_surface_failures;
  return result;
}

}  // namespace

bool build_morphology_pyramid(SkSurface& target, const sk_sp<SkImage>& image, bool erode, bool alpha_only,
    MorphologyPyramid& pyramid, SceneDrawMetrics& metrics) {
  static const auto reduce = compile_spread(combine_source + R"(
    uniform shader image;
    uniform float2 dimensions;
    half4 main(float2 p) {
      float2 q = floor(p)*2+.5;
      float4 a = image.eval(q);
      if (q.x+1 < dimensions.x) a = combine(a,image.eval(q+float2(1,0)));
      if (q.y+1 < dimensions.y) a = combine(a,image.eval(q+float2(0,1)));
      if (all(lessThan(q+1,dimensions))) a = combine(a,image.eval(q+float2(1,1)));
      return half4(a);
    }
  )");
  if (!image || !reduce || std::max(image->width(), image->height()) > (1 << kLevels)) {
    ++metrics.effect_surface_failures;
    return false;
  }
  // Extrema levels occupy at most a geometric series of the input area.
  // Store original premultiplied values, including faint and HDR coverage.
  // Alpha Only stores an actual extremal sample, not unrelated RGB maxima.
  pyramid = {};
  pyramid.levels[0] = image;
  while (pyramid.levels[pyramid.last]->width() > 1 || pyramid.levels[pyramid.last]->height() > 1) {
    const auto& previous = pyramid.levels[pyramid.last];
    auto next = working_surface(target, (previous->width()+1)/2, (previous->height()+1)/2, metrics);
    if (!next) return false;
    SkRuntimeEffectBuilder builder(reduce);
    builder.child("image") = nearest(previous);
    builder.uniform("dimensions") = SkV2{float(previous->width()), float(previous->height())};
    builder.uniform("erode") = int(erode);
    builder.uniform("alphaOnly") = int(alpha_only);
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlendMode(SkBlendMode::kSrc);
    if (!paint.getShader()) {
      ++metrics.effect_surface_failures;
      return false;
    }
    next->getCanvas()->drawPaint(paint);
    ++metrics.draw_calls;
    pyramid.levels[++pyramid.last] = next->makeImageSnapshot();
    if (!pyramid.levels[pyramid.last]) {
      ++metrics.effect_surface_failures;
      return false;
    }
  }
  return true;
}

sk_sp<SkImage> query_morphology_neighborhood(SkSurface& target, const MorphologyPyramid& pyramid,
    const sk_sp<SkImage>& source, const sk_sp<SkShader>& radius, const NeighborhoodKernel& kernel,
    SceneDrawMetrics& metrics) {
  return query_image(target, pyramid, source, radius, kernel, false, metrics);
}

sk_sp<SkImage> spread_light_alpha(SkSurface& target, const sk_sp<SkImage>& input,
    const sk_sp<SkShader>& radius, bool erode, SceneDrawMetrics& metrics) {
  MorphologyPyramid pyramid;
  if (!build_morphology_pyramid(target, input, erode, true, pyramid, metrics)) return nullptr;
  return query_image(target, pyramid, input, radius, NeighborhoodKernel{.erode=erode}, true, metrics);
}

bool draw_neighborhood_morphology(SkSurface& output, const sk_sp<SkImage>& input,
    const sk_sp<SkShader>& distance, const sk_sp<SkShader>& angle, int angle_steps,
    const sk_sp<SkShader>& aspect, int aspect_steps,
    const core::MorphologySettings& settings, double minimum, double maximum, SceneDrawMetrics& metrics) {
  output.getCanvas()->clear(SK_ColorTRANSPARENT);
  for (const bool erode : {false,true}) {
    if (erode ? minimum >= 0 : maximum < 0) continue;
    const NeighborhoodKernel kernel{erode,settings.alpha_only,
        settings.edge_quality == core::MorphologyEdgeQuality::smooth,settings.neighborhood,angle,angle_steps,
        aspect,aspect_steps};
    MorphologyPyramid pyramid;
    if (!build_morphology_pyramid(output, input, erode, settings.alpha_only, pyramid, metrics)) return false;
    const auto image = query_morphology_neighborhood(output, pyramid, input, distance, kernel, metrics);
    if (!image) return false;
    // Erosion and dilation results are transparent where the other applies, so
    // source-over sums them exactly; Plus would clamp HDR color to 1.
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrcOver);
    output.getCanvas()->drawImage(image,0,0,SkSamplingOptions{},&paint);
    ++metrics.draw_calls;
  }
  return true;
}

}  // namespace vecto::renderer::detail
