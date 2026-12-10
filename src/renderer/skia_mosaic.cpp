#include "skia_mosaic.hpp"
#include "skia_cellular_noise.hpp"
#include "skia_effect_parameter.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>
#include <utility>
#include <string>

namespace vecto::renderer::detail {
sk_sp<SkShader> mosaic_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source_bounds, double scale, const sk_sp<SkImage>& input) {
  static const auto runtime = [] {
    const auto result = SkRuntimeEffect::MakeForShader(SkString((std::string("#version 300\n") + std::string(cellular_noise_source()) + R"(
      uniform shader image;
      uniform shader tileSize; uniform shader gapSize; uniform shader angle;
      uniform shader offsetX; uniform shader offsetY; uniform shader irregularity;
      uniform shader evolution; uniform shader chevronWidth; uniform shader chevronHeight;
      uniform float2 origin; uniform float2 extent;
      uniform int mode; uniform int clampEdges;
      float2 rotate(float2 p, float a) {
        return float2(cos(a)*p.x-sin(a)*p.y, sin(a)*p.x+cos(a)*p.y);
      }
      half4 main(float2 p) {
        float size = max(float(tileSize.eval(p).r), 1.0);
        float gap = clamp(float(gapSize.eval(p).r),0.0,.95);
        float a = float(angle.eval(p).r) + (mode==2 ? .7853981634 : 0.0);
        float2 offset = float2(offsetX.eval(p).r,offsetY.eval(p).r);
        float2 q = rotate(p-origin-offset,-a)/size;
        float2 cell = floor(q), f = fract(q), center = cell+.5;
        float edge = min(min(f.x,1.0-f.x),min(f.y,1.0-f.y));
        if (mode==1) {
          // Two right triangles tessellate each square without overlapping samples.
          bool upper = f.y > f.x;
          center = cell + (upper ? float2(1.0/3.0,2.0/3.0) : float2(2.0/3.0,1.0/3.0));
          edge = upper ? min(f.x,1.0-f.y) : min(1.0-f.x,f.y);
          edge = min(edge,abs(f.y-f.x)*.7071067812);
        } else if (mode==3) {
          float2 base = floor(float2(q.x,q.y/.8660254038));
          float best = 1e10;
          for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
            float2 id = base+float2(x,y);
            float2 candidate = float2(id.x+.5*mod(id.y,2.0),id.y*.8660254038);
            float d = dot(q-candidate,q-candidate);
            if (d<best) { best=d; center=candidate; }
          }
          float2 d = q-center;
          edge = .5-max(abs(d.x),max(abs(dot(d,float2(.5,.8660254038))),
                                    abs(dot(d,float2(-.5,.8660254038)))));
        } else if (mode==4) {
          float width = clamp(float(chevronWidth.eval(p).r),.05,10.0);
          float height = clamp(float(chevronHeight.eval(p).r),.05,10.0);
          float2 local = q/float2(width,height), fraction = fract(local);
          float roof = abs(fraction.x-.5);
          float row = floor(local.y-roof);
          center = float2((floor(local.x)+.5)*width,(row+.5)*height);
          float dy = fract(local.y-roof), slope = height/width;
          // Distance in Tile Size units keeps Gap consistent for stretched tiles.
          edge = min(min(fraction.x,1.0-fraction.x)*width,
                     min(dy,1.0-dy)*height/sqrt(1.0+slope*slope));
        } else if (mode==5) {
          edge = .5-length(q-center);
        } else if (mode==6) {
          float jitter = clamp(float(irregularity.eval(p).r),0.0,1.0);
          float evolve = clamp(float(evolution.eval(p).r),-10000.0,10000.0);
          // Match Noise's Evolution: the XY slice at W=evolve through its
          // canonical 3D cellular lattice, not interpolated 2D site positions.
          float3 position=float3(q,evolve);
          CellularNearest3 nearest=cellularNearest3(position,jitter,0.0,2.0);
          center=nearest.feature.xy;
          if(gap>0.0) {
            float3 delta=nearest.feature-position;
            // Only bisectors within half the requested gap affect coverage.
            // Their competitors must be closer than |delta|+gap+one pixel.
            float reach=length(delta)+gap+1.0/size;
            int3 base=int3(floor(position));
            int3 lo=int3(max(floor(position-reach),float3(base)-6));
            int3 hi=int3(min(floor(position+reach),float3(base)+6));
            edge=1e10;
            for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x;++x) {
              int3 id=int3(x,y,z);if(id==nearest.winner)continue;
              float3 other=cellularFeature3(id,jitter)-position;
              float separation=length(other.xy-delta.xy);
              if(separation>1e-12)
                edge=min(edge,(dot(other,other)-dot(delta,delta))/(2.0*separation));
            }
          }
        }
        float2 samplePoint = origin+offset+rotate(center*size,a);
        if (clampEdges!=0) {
          // Do not extend the rectangular source itself; only its tile samples.
          if (any(lessThan(p,origin)) || any(greaterThanEqual(p,origin+extent))) return half4(0);
          // Full interior raster pixels avoid propagating an antialiased boundary
          // into an entire tile. Tiny inputs collapse safely to their midpoint.
          float2 low = min(ceil(origin)+.5,origin+extent*.5);
          float2 high = max(floor(origin+extent)-.5,low);
          samplePoint = clamp(samplePoint,low,high);
        }
        float coverage = 1.0;
        if (gap>0.0 || mode==5) coverage = clamp((edge-gap*.5)*size+.5,0.0,1.0);
        return image.eval(samplePoint)*half(coverage);
      }
    )").c_str()));
    if (!result.effect) std::fprintf(stderr,"Mosaic shader: %s\n",result.errorText.c_str());
    return result.effect;
  }();
  if (!runtime || !input || source_bounds.width<=0 || source_bounds.height<=0) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  const auto& value = effect.mosaic;
  const auto bind = [&](const char* child, const char* property, double base, double multiplier) {
    auto shader = effect_parameter(effect,property,base,bounds,scale,multiplier);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  if (!bind("tileSize","mosaic.size",value.size,scale) ||
      !bind("gapSize","mosaic.gap",value.gap,1) ||
      !bind("angle","mosaic.rotation",value.rotation,.017453292519943295) ||
      !bind("offsetX","mosaic.offset_x",value.offset_x,scale) ||
      !bind("offsetY","mosaic.offset_y",value.offset_y,scale) ||
      !bind("irregularity","mosaic.irregularity",value.irregularity,1) ||
      !bind("evolution","mosaic.evolve",value.evolve,1) ||
      !bind("chevronWidth","mosaic.chevron_width",value.chevron_width,1) ||
      !bind("chevronHeight","mosaic.chevron_height",value.chevron_height,1)) return nullptr;
  builder.child("image") = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kNearest));
  builder.uniform("origin") = SkV2{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("extent") = SkV2{float(source_bounds.width*scale),float(source_bounds.height*scale)};
  builder.uniform("seed3") = 0;
  builder.uniform("mode") = int(value.mode);
  builder.uniform("clampEdges") = int(value.clamp_edges);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
