#include "skia_recursive_repeat.hpp"
#include "skia_effect_parameter.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace vecto::renderer::detail {
namespace {
float radical_inverse(unsigned value, unsigned base) {
  float result = 0, place = 1;
  while (value) { place /= float(base); result += float(value % base)*place; value /= base; }
  return result;
}
}
sk_sp<SkShader> recursive_repeat_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source_bounds, double raster_scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input) {
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader image, progressField, twistField, scaleField, turnField;
      uniform shader driftXField, driftYField, portalField, brightnessField;
      uniform shader centerXField, centerYField, innerRadiusField, outerRadiusField, travelField, softnessField;
      uniform float2 center, poleA, poleB, sourceOrigin, sourceSize, anchors[32];
      uniform float radius, aspect, roundness, sides, joinSoftness;
      uniform float travel, unwind, stagger, closure, referenceScale, spiralDirection;
      uniform float portalSpread, branchSpread, branchReach, rootScale;
      uniform float tileSides, tileRadius, mirrorCenter, mirrorRadius2;
      uniform int mode, levels, shape, reverseOrder, antialias, portalCount, branchCount;
      float2 rotatePoint(float2 p, float a) {
        return float2(cos(a)*p.x-sin(a)*p.y, sin(a)*p.x+cos(a)*p.y);
      }
      float2 complexProduct(float2 a, float2 b) {
        return float2(a.x*b.x-a.y*b.y,a.x*b.y+a.y*b.x);
      }
      float2 complexQuotient(float2 a, float2 b) {
        float denominator = dot(b,b);
        if (denominator < 1e-12) return float2(1e6);
        return clamp(float2(dot(a,b),a.y*b.x-a.x*b.y)/denominator,-1e6,1e6);
      }
      // Scaling/rotating the bipolar ratio produces a Mobius transform with
      // two fixed points. Copies follow curved paths between them, rather than
      // duplicating the one-center Droste tunnel.
      float2 toTunnel(float2 p) {
        if (mode != 1) return p-center;
        return radius*complexQuotient((p-poleA)/radius,(p-poleB)/radius);
      }
      float2 fromTunnel(float2 q) {
        if (mode != 1) return center+q;
        float2 ratio = q/radius;
        return poleA+complexProduct(poleB-poleA,complexQuotient(ratio,ratio-float2(1,0)));
      }
      // Signed distance in normalized portal space. This also avoids singular
      // polygon/rounded-rectangle mappings when the last opening closes.
      float portalDistance(float2 v) {
        if (shape == 0) return length(v)-1;
        if (shape == 1) return max(abs(v.x),abs(v.y))-1;
        if (shape == 2) {
          float2 d = abs(v)-float2(1-roundness);
          return length(max(d,0))+min(max(d.x,d.y),0)-roundness;
        }
        float sector = 6.28318530718/sides;
        float angle = atan(v.y,v.x)+1.57079632679;
        float folded = mod(angle+sector*.5,sector)-sector*.5;
        return length(v)*cos(folded)-cos(sector*.5);
      }
      float levelPhase(int index, float progress) {
        float rank = float(index)/max(float(levels-1),1);
        if (reverseOrder != 0) rank = 1-rank;
        float phase = clamp((progress-stagger*rank)/(1-stagger),0,1);
        return mix(phase,phase*phase*(3-2*phase),closure);
      }
      float coverage(float distance, float opening) {
        float edge = max(joinSoftness,.5/max(opening,1e-5));
        // Subpixel two-dimensional windows disappear by area, not radius.
        float subpixel = clamp(opening*2,0,1);
        return (1-smoothstep(-edge,edge,distance))*subpixel*subpixel;
      }
      // Path addresses stay fixed in source space as the image moves. The small
      // integer hash is exactly representable and never uses transformed pixels.
      float2 pathAnchor(float identity) {
        return sourceOrigin+sourceSize*float2(mod(identity*73+19,4093),mod(identity*151+47,4093))/4093;
      }
      float cameraTravel(float progress) {
        // Match the actual zoom, including its numerical bound, in level units.
        return clamp(log(referenceScale)*travel*progress,-13.8,13.8)/log(referenceScale);
      }
      float4 shadeRepeat(float4 color, float viewDepth, float2 anchor, float progress) {
        float depth = max(0,viewDepth);
        float rank = reverseOrder == 0 ? depth : max(0,float(levels+1)-depth);
        // The falloff follows the camera. Fields still sample each copy's fixed
        // source-space anchor while its distance from the view changes.
        color.rgb = clamp(color.rgb*exp2(clamp(brightnessField.eval(anchor).r*rank*progress,-12,12)),-65504,65504);
        return color;
      }
      float2 tunnelPoint(float2 p, float progress) {
        float deformation = progress*(1-unwind*(1-progress));
        float zoom = exp(clamp(log(referenceScale)*travel*progress,-13.8,13.8));
        float2 q = toTunnel(p)*zoom;
        float portalRadius = radius*max(0,portalField.eval(p).r);
        float winding = max(0,log(max(portalRadius/referenceScale,1e-5)/max(length(q),1e-5)))/(-log(referenceScale));
        float angle = twistField.eval(p).r*min(winding,32)*deformation;
        return rotatePoint(q,-angle);
      }
      half4 repeatArtwork(float2 p, float progress, float4 home) {
        float deformation = progress*(1-unwind*(1-progress));
        float2 q = tunnelPoint(p,progress);
        float cameraDepth = cameraTravel(progress);
        float portalRadius = radius*max(0,portalField.eval(p).r);
        float4 layer = home, result = home;
        float weight = 1, identity = 0;
        for (int i=0; i<32; ++i) {
          if (i >= levels) break;
          float phase = levelPhase(i,progress);
          float opening = portalRadius*phase;
          float2 anchor = anchors[i];
          if (mode == 2) {
            float sector = 6.28318530718/float(portalCount);
            float slot = floor((atan(q.y,q.x)+1.57079632679)/sector+.5);
            float angle = slot*sector-1.57079632679;
            float spread = radius*portalSpread*phase;
            q -= spread*float2(cos(angle),sin(angle));
            // Circular apertures fit disjoint angular cells at every generation.
            opening = min(opening,spread*sin(sector*.5)*.96);
            identity = mod(identity*37+mod(slot,float(portalCount))+1,4093);
            anchor = pathAnchor(identity);
          }
          if (opening <= 0) return half4(result);
          float2 v = q/float2(opening*(mode == 2 ? 1 : aspect),opening);
          float distance = mode == 2 ? length(v)-1 : portalDistance(v);
          // A pixel-wide coverage ramp remains at hard joins. Authored softness
          // scales with the portal, so tiny levels never require more surfaces.
          weight *= coverage(distance,opening);
          if (weight <= 0) return half4(result);
          float scale = clamp(scaleField.eval(anchor).r,.05,.95)*max(phase,.001);
          float turn = turnField.eval(anchor).r*deformation;
          float2 drift = float2(driftXField.eval(anchor).r,driftYField.eval(anchor).r)*phase;
          q = rotatePoint(q-drift,-turn)/scale;
          float4 next = shadeRepeat(float4(image.eval(fromTunnel(q))),float(i+1)-cameraDepth,anchor,progress);
          // Accumulate differences so identical layers preserve the home
          // exactly, rather than repeatedly rounding half-precision coverage sums.
          result += weight*(next-layer);
          layer = next;
        }
        return half4(result);
      }
      half4 branchArtwork(float2 p, float progress, float4 home) {
        float deformation = progress*(1-unwind*(1-progress));
        float root = mix(1,rootScale,progress*progress);
        float2 q = tunnelPoint(p,progress)/root;
        float cameraDepth = cameraTravel(progress);
        float4 result = home;
        float weight = 1, identity = 0, footprint = root;
        float portal = max(0,portalField.eval(p).r);
        for (int i=0; i<32; ++i) {
          if (i >= levels) break;
          float phase = levelPhase(i,progress);
          if (phase <= 0 || portal <= 0) break;
          // Inverse fan IFS: each point follows its nearest child sector. This
          // bounds work by depth rather than the exponentially growing tree.
          float angle = mod(atan(q.y,q.x)+4.71238898038,6.28318530718)-3.14159265359;
          float slot = clamp(floor((angle/branchSpread+.5)*float(branchCount-1)+.5),0,float(branchCount-1));
          float direction = (slot/float(branchCount-1)-.5)*branchSpread-1.57079632679;
          identity = mod(identity*37+slot+1,4093);
          float2 anchor = pathAnchor(identity);
          float scale = clamp(scaleField.eval(anchor).r,.05,.95);
          float2 offset = radius*branchReach*phase*float2(cos(direction),sin(direction));
          float2 drift = float2(driftXField.eval(anchor).r,driftYField.eval(anchor).r)*phase;
          float support = radius*max(1.5,branchReach/(1-scale))*portal*2*phase;
          float2 child = q-offset-drift;
          weight *= coverage(length(child)/max(support,1e-5)-1,support*footprint);
          if (weight <= 0) break;
          float turn = (direction+1.57079632679+turnField.eval(anchor).r)*deformation;
          q = rotatePoint(child,-turn)/(scale*max(phase,.001));
          footprint *= scale*phase;
          float4 next = shadeRepeat(float4(image.eval(center+q)),float(i+1)-cameraDepth,anchor,progress);
          next *= weight*phase;
          // Children are copies composited over their parent. Their transparent
          // regions preserve the parent, unlike the replacement portal modes.
          result = next+result*(1-next.a);
        }
        return half4(result);
      }
      half4 hyperbolicArtwork(float2 p, float progress, float4 home) {
        float disk = radius*max(0,portalField.eval(p).r);
        if (disk <= 0) return half4(home);
        float2 z = (p-center)/float2(disk*aspect,disk);
        float radial = length(z);
        float diskMask = coverage(radial-1,disk);
        if (diskMask <= 0 || radial >= 1) return half4(home);
        float deformation = progress*(1-unwind*(1-progress));
        float winding = log((1+radial)/max(1-radial,1e-5));
        z = rotatePoint(z,-twistField.eval(p).r*winding*deformation);
        // Measure view depth before transporting tiles, in neighboring tile
        // center distances. Lighting stays centered on the camera during Travel.
        float viewDepth = winding/log((mirrorCenter+1)/(mirrorCenter-1));
        // A disk automorphism transports complete tiles through the Poincare
        // disk, carrying their fixed reflection-path identity for Fields.
        float e = exp(clamp(travel*progress*.7,-8.4,8.4));
        float shift = (e-1)/(e+1);
        z = complexQuotient(z+float2(shift,0),float2(1,0)+shift*z);
        float sector = 6.28318530718/tileSides;
        float identity = 0, turn = 0;
        float2 anchor = anchors[0];
        int depth = 0;
        bool resolved = false;
        for (int i=0; i<33; ++i) {
          float side = floor(atan(z.y,z.x)/sector+.5);
          float2 mirror = mirrorCenter*float2(cos(side*sector),sin(side*sector));
          float2 delta = z-mirror;
          float distance2 = dot(delta,delta);
          if (distance2 >= mirrorRadius2-1e-6) { resolved = true; break; }
          if (i >= levels) break;
          z = mirror+delta*(mirrorRadius2/max(distance2,1e-8));
          identity = mod(identity*37+mod(side,tileSides)+1,4093);
          anchor = pathAnchor(identity);
          turn += turnField.eval(anchor).r*deformation;
          depth = i+1;
        }
        if (!resolved) return half4(home);
        float phase = levelPhase(depth == 0 ? 0 : depth-1,progress);
        if (phase <= 0) return half4(home);
        float window = tileRadius*phase;
        float mask = diskMask*coverage(length(z)/max(window,1e-20)-1,disk*window);
        float extent = depth == 0 ? mix(disk,radius/tileRadius,progress*progress) : radius/(tileRadius*max(phase,.001));
        float2 source = center+rotatePoint(z,-turn)*extent;
        float4 next = shadeRepeat(float4(image.eval(source)),viewDepth,anchor,progress);
        return half4(mix(home,next,mask));
      }
      half4 artwork(float2 p, float progress, float4 home) {
        if (mode == 3) return branchArtwork(p,progress,home);
        if (mode == 4) return hyperbolicArtwork(p,progress,home);
        return repeatArtwork(p,progress,home);
      }
      // Invert the conformal log-space rotation/scale: (u,v) -> (u+b*v,v-b*u).
      // A full angular turn advances u by exactly one band width. Folding that
      // width therefore joins the angular branch cut, unlike a radius-only swirl.
      float4 continuousDroste(float2 p) {
        // Every Field reads the original input point, never the mapped source.
        float innerRadius = radius*max(.001,innerRadiusField.eval(p).r);
        float outerRadius = radius*max(.001,outerRadiusField.eval(p).r);
        if (outerRadius <= innerRadius*1.001) return float4(image.eval(p));
        float2 origin = sourceOrigin+sourceSize*.5+float2(centerXField.eval(p).r,centerYField.eval(p).r);
        float band = log(outerRadius/innerRadius);
        float slope = spiralDirection*band/6.28318530718;
        float2 q = p-origin;
        // Camera-relative depth is measured before Travel. The light stays with
        // the viewer while the source band moves through this fixed depth ramp.
        float depth = max(0,-log(max(length(q),.25)/outerRadius)/band);
        q -= float2(driftXField.eval(p).r,driftYField.eval(p).r)*depth;
        float u = log(max(length(q),.25)/outerRadius);
        float v = (dot(q,q) > 1e-12 ? atan(q.y,q.x) : 0)-twistField.eval(p).r*depth;
        float turn = turnField.eval(p).r;
        float angularPeriod = 1+spiralDirection*turn/6.28318530718;
        float phase = travelField.eval(p).r;
        float mappedU = angularPeriod*u+slope*v+phase*band;
        float copy = floor(mappedU/band)+1;
        // Carry Turn through both the log transform and the wrapping period.
        // The angular branch cut still advances exactly one repeat.
        float mappedV = angularPeriod*v-slope*u+(phase-copy)*turn;
        float t = mod(mappedU,band)/band;
        float sourceRadius = outerRadius*exp((t-1)*band);
        float4 color = float4(image.eval(origin+sourceRadius*float2(cos(mappedV),sin(mappedV))));
        float softness = clamp(softnessField.eval(p).r,0,1)*.5;
        if (softness > 0) {
          // Blend the two sides inside the source band; do not sample beyond it.
          float alternateRadius = outerRadius*exp(-t*band);
          float alternateAngle = mappedV+(t < .5 ? turn : -turn);
          float weight = .5*(1-smoothstep(0,softness,min(t,1-t)));
          color = mix(color,float4(image.eval(origin+alternateRadius*float2(cos(alternateAngle),sin(alternateAngle)))),weight);
        }
        float rank = reverseOrder == 0 ? depth : -depth;
        color.rgb = clamp(color.rgb*exp2(clamp(brightnessField.eval(p).r*rank,-12,12)),-65504,65504);
        return color;
      }
      half4 main(float2 p) {
        float progress = clamp(progressField.eval(p).r,0,1);
        // Do not supersample the endpoint: zero is the exact original texel,
        // including transparent edges, at every quality and with any settings.
        if (progress <= 0) return image.eval(p);
        if (mode == 5) {
          if (outerRadiusField.eval(p).r <= innerRadiusField.eval(p).r*1.001) return image.eval(p);
          float4 mapped;
          if (antialias != 0)
            mapped = (continuousDroste(p+float2(-.25,-.25))+continuousDroste(p+float2(.25,-.25))+
                      continuousDroste(p+float2(-.25,.25))+continuousDroste(p+float2(.25,.25)))*.25;
          else mapped = continuousDroste(p);
          return half4(mix(float4(image.eval(p)),mapped,progress));
        }
        if (mode == 1 && length(poleA-poleB)/radius < 1e-6) return image.eval(p);
        // Keep one pixel-centered home sample while antialiasing recursive
        // windows. Supersampling home would blur untouched artwork and jump
        // back to sharp pixels when the last window reaches zero.
        float4 home = image.eval(mode >= 3 || (travel == 0 && twistField.eval(p).r == 0)
            ? p : fromTunnel(tunnelPoint(p,progress)));
        if (mode == 3) {
          float root = mix(1,rootScale,progress*progress);
          home = mix(home,float4(image.eval(center+tunnelPoint(p,progress)/root)),progress);
        }
        if (antialias == 0) return artwork(p,progress,home);
        return half4((float4(artwork(p+float2(-.25,-.25),progress,home))+
                      float4(artwork(p+float2(.25,-.25),progress,home))+
                      float4(artwork(p+float2(-.25,.25),progress,home))+
                      float4(artwork(p+float2(.25,.25),progress,home)))*.25);
      }
    )"));
    if (!compiled.effect) std::fprintf(stderr,"Recursive Repeat shader: %s\n",compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime || !input) return {};
  const auto& s = effect.recursive_repeat;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  const auto parameter = [&](const char* shader, const char* property, double base, double multiplier=1) {
    builder.child(shader) = effect_parameter(effect,property,base,bounds,raster_scale,multiplier);
  };
  constexpr double radians = std::numbers::pi/180.;
  parameter("progressField","recursive_repeat.progress",s.progress);
  parameter("twistField","recursive_repeat.spiral_twist",s.spiral_twist,radians);
  parameter("scaleField","recursive_repeat.scale",s.scale);
  parameter("turnField","recursive_repeat.turn",s.turn,radians);
  parameter("driftXField","recursive_repeat.drift_x",s.drift_x,raster_scale);
  parameter("driftYField","recursive_repeat.drift_y",s.drift_y,raster_scale);
  parameter("portalField","recursive_repeat.portal_size",s.portal_size);
  parameter("brightnessField","recursive_repeat.brightness",s.brightness);
  parameter("centerXField","recursive_repeat.center_x",s.center_x,raster_scale);
  parameter("centerYField","recursive_repeat.center_y",s.center_y,raster_scale);
  parameter("innerRadiusField","recursive_repeat.inner_radius",s.inner_radius);
  parameter("outerRadiusField","recursive_repeat.outer_radius",s.outer_radius);
  parameter("travelField","recursive_repeat.travel",s.travel);
  parameter("softnessField","recursive_repeat.join_softness",s.join_softness);
  const float x = float((source_bounds.x-bounds.x)*raster_scale), y = float((source_bounds.y-bounds.y)*raster_scale);
  const float width = float(source_bounds.width*raster_scale), height = float(source_bounds.height*raster_scale);
  builder.uniform("sourceOrigin") = SkV2{x,y};
  builder.uniform("sourceSize") = SkV2{width,height};
  builder.uniform("center") = SkV2{x+width*.5f+float(s.center_x*raster_scale),y+height*.5f+float(s.center_y*raster_scale)};
  builder.uniform("poleA") = SkV2{x+width*.5f+float(s.pole_a_x*raster_scale),y+height*.5f+float(s.pole_a_y*raster_scale)};
  builder.uniform("poleB") = SkV2{x+width*.5f+float(s.pole_b_x*raster_scale),y+height*.5f+float(s.pole_b_y*raster_scale)};
  builder.uniform("mode") = int(s.mode);
  builder.uniform("portalCount") = int(s.portal_count);
  builder.uniform("portalSpread") = float(s.portal_spread);
  builder.uniform("branchCount") = int(s.branch_count);
  builder.uniform("branchSpread") = float(s.branch_spread*radians);
  builder.uniform("branchReach") = float(s.branch_reach);
  builder.uniform("rootScale") = float(s.root_scale);
  constexpr std::array<std::array<double,2>,5> tilings{{{7,3},{8,3},{5,4},{4,5},{3,7}}};
  const auto tiling = tilings[static_cast<std::size_t>(s.tiling)];
  const double a = std::numbers::pi/tiling[0], b = std::numbers::pi/tiling[1];
  const double tile_radius = std::sqrt(std::cos(a+b)/std::cos(a-b));
  const double mirror_center = (1+tile_radius*tile_radius)/(2*tile_radius*std::cos(a));
  builder.uniform("tileSides") = float(tiling[0]);
  builder.uniform("tileRadius") = float(tile_radius);
  builder.uniform("mirrorCenter") = float(mirror_center);
  builder.uniform("mirrorRadius2") = float(mirror_center*mirror_center-1);
  std::array<float,64> anchors{};
  for (unsigned i=0; i<32; ++i) {
    anchors[2*i] = x+width*radical_inverse(i+1,2);
    anchors[2*i+1] = y+height*radical_inverse(i+1,3);
  }
  builder.uniform("anchors").set(anchors.data(),int(anchors.size()));
  builder.uniform("radius") = std::max(.001f,std::min(width,height)*.5f);
  builder.uniform("aspect") = float(s.portal_aspect);
  builder.uniform("roundness") = float(s.portal_roundness);
  builder.uniform("sides") = float(s.portal_sides);
  builder.uniform("joinSoftness") = float(s.join_softness);
  builder.uniform("travel") = float(s.travel);
  builder.uniform("unwind") = float(s.unwind);
  builder.uniform("stagger") = float(s.level_stagger);
  builder.uniform("closure") = float(s.closure_softness);
  builder.uniform("referenceScale") = float(s.scale);
  builder.uniform("spiralDirection") = s.spiral_direction == core::RecursiveSpiralDirection::clockwise ? 1.f : -1.f;
  builder.uniform("levels") = int(s.levels);
  builder.uniform("shape") = int(s.portal_shape);
  builder.uniform("reverseOrder") = int(s.order == core::RecursiveOrder::inner_to_outer);
  builder.uniform("antialias") = int(quality != core::EvaluationQuality::interactive);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
