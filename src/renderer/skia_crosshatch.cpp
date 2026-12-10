#include "skia_crosshatch.hpp"
#include "skia_refinement_yield.hpp"
#include "skia_brush_grain_sksl.hpp"
#include "skia_flow_blur.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_optical_flow_shader.hpp"
#include "skia_working_color.hpp"
#include "skia_scene_draw.hpp"
#include "vecto/core/brush.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "skia_effect_parameter.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>
#include <utility>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The tone and orientation channels share the same color interpretation. Hue is
// circular: a scalar red-to-cyan contrast for tone, a unit circle for directions.
constexpr auto signalSource = R"(
  float3 displayRgb(float4 c) {
    float3 v = clamp(lightStraight(c,.00001),0,1);
    return mix(12.92*v,1.055*pow(v,float3(1./2.4))-.055,step(float3(.0031308),v));
  }
  float3 hsv(float3 c) {
    float hi=max(c.r,max(c.g,c.b)), lo=min(c.r,min(c.g,c.b));
    float d=hi-lo, h=0;
    if(d>.00001) {
      if(hi==c.r) h=(c.g-c.b)/d;
      else if(hi==c.g) h=2+(c.b-c.r)/d;
      else h=4+(c.r-c.g)/d;
      h=fract(h/6+1);
    }
    return float3(h,hi>.00001?d/hi:0,hi);
  }
  float tone(float4 c, int mode) {
    if(mode==0) return sqrt(clamp(dot(lightStraight(c,.00001),float3(.2126,.7152,.0722)),0,1));
    if(mode==8) return clamp(c.a,0,1);
    float3 rgb=displayRgb(c), v=hsv(rgb);
    if(mode==1) return v.z;
    if(mode==2) return (v.z+min(rgb.r,min(rgb.g,rgb.b)))*.5;
    if(mode==3) return v.y;
    if(mode==4) return .5-.5*cos(v.x*6.28318530718)*v.y;
    return mode==5?rgb.r:mode==6?rgb.g:rgb.b;
  }
)";
// Trace from each shaded pixel towards stable seed points. Distance to each
// traced segment makes continuous pen marks even with a bounded step count.
// Trace in current stage pixels, but measure seeds in reference-stage pixels.
// Origin accounts for cropping; video maps anchor that space to the clip reference.
constexpr auto source = R"(
  uniform float pixelScale; uniform float2 origin; uniform int steps;
  uniform shader image; uniform shader guide; uniform shader motion;
  uniform shader clusteringMap; uniform shader overlapMap;
  uniform shader averagingMap; uniform shader forwardMotion;
  uniform int inkMode; uniform int hasForward;
  uniform int strokesOnly; uniform float4 inkCustom;
  uniform int toneMode; uniform int motionMode;
  uniform int toneInvert; uniform int directionInvert;
  float inkDemand(float4 c) {
    float value=tone(c,toneMode);
    return toneInvert!=0 ? value : 1-value;
  }
  uniform float4 imageBounds; uniform float2 gridSize;
  uniform float4 camera; uniform float2 cameraCenter;
  float2 reference(float2 p) {
    if(motionMode==0) return p;
    float2 g=((p+origin)/pixelScale-imageBounds.xy)/imageBounds.zw*gridSize;
    float2 v=g-cameraCenter-camera.zw;
    float a=1+camera.x, b=camera.y;
    float2 r=float2(a*v.x+b*v.y,-b*v.x+a*v.y)/max(a*a+b*b,.0001)+cameraCenter;
    if(motionMode==2) {
      float4 m=motion.eval(clamp(g,float2(.5),gridSize-.5));
      r=mix(r,g-m.xy,smoothstep(.1,.5,m.z));
    }
    return (imageBounds.xy+r/gridSize*imageBounds.zw)*pixelScale-origin;
  }
  float2 currentAnchor(float2 seed) {
    if(motionMode==0) return seed;
    float2 r=((seed+origin)/pixelScale-imageBounds.xy)/imageBounds.zw*gridSize;
    float2 v=r-cameraCenter;
    float a=1+camera.x,b=camera.y;
    float2 g=float2(a*v.x-b*v.y,b*v.x+a*v.y)+cameraCenter+camera.zw;
    if(motionMode==2 && hasForward!=0) {
      float4 m=forwardMotion.eval(clamp(r,float2(.5),gridSize-.5));
      g=mix(g,r+m.xy,smoothstep(.1,.5,m.z));
    }
    return (imageBounds.xy+g/gridSize*imageBounds.zw)*pixelScale-origin;
  }
  float3 strokeColor(float2 seed) {
    float2 anchor=currentAnchor(seed);
    float radius=max(0,averagingMap.eval(anchor).r);
    float4 sum=image.eval(anchor);
    if(radius>0) {
      sum*=4;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        if(x==0 && y==0) continue;
        float weight=(x==0 || y==0)?2:1;
        sum+=weight*image.eval(currentAnchor(seed+float2(float(x),float(y))*radius));
      }
    }
    // Average premultiplied color and coverage together, avoiding dark fringes.
    // Zero-alpha light is weighted from the mean of the 16 taps (or one).
    float4 mean = sum/(radius>0 ? 16.0 : 1.0);
    float w = lightWeight(mean);
    return sum.a>.00001 ? max(sum.rgb/sum.a,float3(0)) : w>0 ? max(mean.rgb/w,float3(0)) : float3(1);
  }
  uniform shader lengthMap; uniform shader widthMap; uniform shader spacingMap;
  uniform shader angleMap; uniform shader followingMap; uniform shader irregularityMap;
  uniform shader brushWidthMap; uniform shader detailMap; uniform shader textureStrengthMap;
  uniform int paintMode;

  float clusterNoise(float2 p) {
    float2 cell=floor(p), f=fract(p); f=f*f*(3-2*f);
    return mix(mix(hashRound(cell),hashRound(cell+float2(1,0)),f.x),
        mix(hashRound(cell+float2(0,1)),hashRound(cell+float2(1,1)),f.x),f.y);
  }
  float2 facing(float2 d, float2 previous) {
    return dot(d,previous)<0 ? -d : d;
  }
  // The direction where nothing follows the image: tangent() with Following 0.
  float2 authoredTangent(float angle, float offset) {
    float2 axis = float2(cos(2*angle),sin(2*angle));
    float a = length(axis) > .0001 ? .5*atan(axis.y,axis.x)+offset : angle+offset;
    return float2(cos(a),sin(a));
  }
  float2 tangent(float2 p, float2 previous, float angle, float follow, float offset) {
    float3 t = float3(guide.eval(p).rgb);
    float delta = length(float2(t.x-t.y, 2*t.z));
    float confidence = smoothstep(.03,.35,delta / max(t.x+t.y,1e-8));
    float theta = delta > 1e-8 ? .5*atan(2*t.z,t.x-t.y)+(directionInvert!=0 ? 0 : 1.57079632679) : angle;
    // Blend unoriented axes in doubled-angle space to avoid the +/-pi seam.
    float2 axis = mix(float2(cos(2*angle),sin(2*angle)),
        float2(cos(2*theta),sin(2*theta)), follow*confidence);
    float a = length(axis) > .0001 ? .5*atan(axis.y,axis.x)+offset : angle+offset;
    return facing(float2(cos(a),sin(a)),previous);
  }
  float4 main(float2 p) {
    float4 original = image.eval(p);
    float weight = lightWeight(original,.00001);
    if (weight <= 0) return original;
    bool paint = paintMode != 0;
    float darkness = inkDemand(original);
    float span = max(2*pixelScale, lengthMap.eval(p).r);
    float spacing = max(2*pixelScale, spacingMap.eval(p).r);
    float pen = max(.1*pixelScale, widthMap.eval(p).r);
    float brush = max(pixelScale, brushWidthMap.eval(p).r);
    float angle = angleMap.eval(p).r * .01745329252;
    float follow = clamp(followingMap.eval(p).r,0,1);
    float rough = clamp(irregularityMap.eval(p).r,0,1);
    float cluster = paint ? 0 : clamp(clusteringMap.eval(p).r,0,1);
    float overlap=clamp(overlapMap.eval(p).r,0,.9);
    float2 rp=reference(p);
    float2 rx=reference(p+float2(1,0))-rp, ry=reference(p+float2(0,1))-rp;
    float referenceScale=clamp(sqrt(abs(rx.x*ry.y-rx.y*ry.x)),.1,10);
    float2 base=float2(cos(angle),sin(angle));
    float2 currentBase=float2(ry.y*base.x-ry.x*base.y,-rx.y*base.x+rx.x*base.y);
    float currentAngle=atan(currentBase.y,currentBase.x);
    // Paint: finer passes fill areas whose color changes within half the widest
    // brush. Detail lowers the change a finer pass needs.
    float localDetail = 0;
    float detailAmount = 0;
    float textureAmount = 0;
    if (paint) {
      detailAmount = clamp(detailMap.eval(p).r,0,1);
      textureAmount = clamp(textureStrengthMap.eval(p).r,0,1);
      float3 center = lightStraight(original,.00001);
      for (int k=0; k<4; ++k) {
        float a = float(k)*1.57079632679;
        float3 c = lightStraight(image.eval(p+float2(cos(a),sin(a))*(.5*brush)),.00001);
        localDetail = max(localDetail, length(c-center));
      }
    }
    // Paint starts from the image itself; each pass lays its strokes over it.
    float3 painted = lightStraight(original,.00001);
    // Each pass leaves the mark under the top one, then the top one (slots 2k, 2k+1).
    // They are textured and laid down after the passes from one call site, so the
    // grain is compiled once rather than inlined for every pass.
    float slotCover[6];
    float2 slotSeed[6];
    float4 slotShape[6];  // along, across (brush widths), rank, edge
    for (int k=0; k<6; ++k) {
      slotCover[k] = 0;
      slotSeed[k] = p;
      slotShape[k] = float4(0);
    }
    float ink = 0;
    float2 colorSeed=p;
    // Paint stops strokes at luminance edges; Hatch at its Tone Source edges.
    int stopMode = paint ? 0 : toneMode;
    float originalTone = tone(original,stopMode);
    // Following 0 keeps the authored angle: the trace is a straight line that never reads the guide.
    bool straight = follow <= 0;
    for (int layer=0; layer<3; ++layer) {
      // Hatch: three tone layers crossing at 60 degrees. Paint: three passes of
      // halving brush width along the same flow, finer passes only where detailed.
      float size = paint ? exp2(-float(layer)) : 1;
      float strength = 0;
      if (paint) {
        float threshold = float(layer)*.35*(1-detailAmount);
        strength = layer==0 ? 1 : smoothstep(threshold-.04,threshold+.04,localDetail);
      } else {
        float threshold = float(layer)*.24;
        strength = smoothstep(threshold+.025,threshold+.23,darkness);
      }
      if (strength <= 0) continue;
      float offset = paint || layer==0 ? 0 : layer==1 ? 1.0471975512 : -1.0471975512;
      float markWidth = paint ? brush*size : pen;
      float passSpan = paint ? max(span*sqrt(size),1.5*markWidth) : span;
      float rowSpacing = paint ? .55*markWidth : spacing;
      // A mark is traced half its length to each side, in steps of about one pixel: a short
      // mark needs few of them. The quality's step count stays the limit, for long marks.
      float reach = passSpan / (2*referenceScale);
      int count = int(clamp(ceil(reach),1,float(steps)));
      float ds = reach / float(count);
      float seedAngle = angle + offset;
      float2 seedAxis = float2(cos(seedAngle),sin(seedAngle));
      float alongCell = max(paint ? markWidth : rowSpacing,passSpan*(1-overlap));
      float2 cellSize = float2(alongCell,rowSpacing*mix(1,.5,cluster));
      float2 start = float2(cos(currentAngle+offset),sin(currentAngle+offset));
      float2 authored = authoredTangent(currentAngle,offset);
      float2 initial = facing(authored,start);
      if (!straight) initial = tangent(p,start,currentAngle,follow,offset);
      // Paint keeps the topmost mark (highest rank) and the strongest one under it.
      float topRank = -1;
      float topCover = 0;
      float topEdge = 0;
      float2 topSeed = p;
      float2 topUv = float2(0);
      float underRank = -1;
      float underCover = 0;
      float underEdge = 0;
      float2 underSeed = p;
      float2 underUv = float2(0);
      for (int side=0; side<2; ++side) {
        float2 q = p;
        float2 previous = side==0 ? initial : -initial;
        for (int i=0; i<32; ++i) {
          if (i>=count) break;
          float2 d = facing(authored,previous);
          float2 mid = d;
          if (!straight) {
            d = tangent(q,previous,currentAngle,follow,offset);
            mid = tangent(q+d*(.5*ds),d,currentAngle,follow,offset);
          }
          float2 next = q+mid*ds;
          float4 sampleColor = image.eval(next);
          if (lightWeight(sampleColor,.00001) <= .00001 || abs(tone(sampleColor,stopMode)-originalTone)>.22) break;
          float2 rq=reference(q), rn=reference(next);
          float2 center = .5*(rq+rn);
          // The lattice is the mark grid turned by the layer's angle (seedAxis).
          float2 turned = center+origin;
          float2 lattice = float2(seedAxis.x*turned.x+seedAxis.y*turned.y,seedAxis.x*turned.y-seedAxis.y*turned.x);
          float rowBase = floor(lattice.y/cellSize.y);
          // Nearest row and its transverse neighbors avoid truncating a mark
          // at a cell boundary when width or controlled jitter is increased.
          // Wide Paint marks reach two rows away.
          for (int neighbor=-2; neighbor<=2; ++neighbor) {
            if (!paint && (neighbor < -1 || neighbor > 1)) continue;
            float row = rowBase + float(neighbor);
            // Irregularity staggers each row along the marks, so mark ends do not
            // line up in columns across rows. A quarter Irregularity staggers fully.
            float phase = hashRound(float2(row,float(layer)*31.3+2.7))*min(1,4*rough);
            float2 id = float2(floor(lattice.x/cellSize.x-phase),row);
            float random = hashRound(id+float2(float(layer)*17.7,5.2));
            // Never compress repeated blocks of rows. Stable jitter and smoothly
            // varying density break up the lattice without moving its phase by tone.
            // Jitter stays inside the seed's cell, which the trace visits along the mark.
            float2 jitter = float2((random-.5)*max(rough,cluster*.9),
                (hashRound(id+19.1)-.5)*max(rough*.9,cluster*.9));
            float2 placed = (id+float2(.5+phase,.5)+jitter)*cellSize;
            // Irregularity also shortens marks by up to half their Stroke Length.
            float markSpan = passSpan*(1-.5*rough*hashRound(id+float2(41.7,float(layer)*9.1)));
            float2 seed = float2(seedAxis.x*placed.x-seedAxis.y*placed.y,seedAxis.y*placed.x+seedAxis.x*placed.y)-origin;
            float rank=hashRound(id+float2(73.1,float(layer)*23.7));
            float keep=1;
            if(cluster>0) {
              float2 delta=seed-rq;
              float determinant=rx.x*ry.y-rx.y*ry.x;
              float2 sourceSeed=q+float2(ry.y*delta.x-ry.x*delta.y,-rx.y*delta.x+rx.x*delta.y)/
                  (abs(determinant)>.0001 ? determinant : 1);
              float4 seedColor=image.eval(sourceSeed);
              float demand=inkDemand(seedColor);
              float2 noisePoint=(seed+origin)/max(span,spacing*7);
              float variation=clusterNoise(noisePoint+float2(float(layer)*13.3,7.1));
              float density=clamp(.08+.92*demand+.65*(variation-.5),0,1);
              float probability=mix(1,density,cluster);
              keep=smoothstep(rank-.08,rank+.08,probability);
              if(lightWeight(seedColor,.00001)<=.00001) keep=0;
            }
            float2 segment = rn-rq;
            float u = clamp(dot(seed-rq,segment)/max(dot(segment,segment),.00001),0,1);
            float2 offsetToSeed = seed-(rq+u*segment);
            float distance = length(offsetToSeed);
            float travel = (float(i)+u)*ds*referenceScale;
            if (paint) {
              // Paint marks keep their full width and round off only near their ends.
              float ends = 1-smoothstep(markSpan*.4,markSpan*.5,travel);
              float radius = .5*markWidth*(1-rough*.2+rough*.4*random)*sqrt(max(ends,0));
              float cover = 1-smoothstep(max(0,radius-.65*referenceScale),radius+.65*referenceScale,distance);
              cover *= strength;
              if (cover > .02) {
                // A wide stroke reaches sideways across edges the trace stops at.
                // It fades out over pixels whose color differs strongly from its
                // anchor's, so background strokes do not paint into the shape.
                float4 anchorColor = image.eval(currentAnchor(seed));
                float anchorWeight = lightWeight(anchorColor,.00001);
                float difference = length(lightStraight(anchorColor,.00001)-lightStraight(original,.00001));
                cover *= anchorWeight > .00001 ? 1-smoothstep(.12,.3,difference) : 0;
              }
              if (cover > .02) {
                float cross = segment.x*offsetToSeed.y-segment.y*offsetToSeed.x;
                float across = cross < 0 ? -distance : distance;
                float2 uv = float2(side==0 ? travel : -travel,across)/max(markWidth,.0001);
                float edge = clamp(distance/max(radius,.0001),0,1);
                if (rank == topRank) {
                  // The same mark met again from another trace step.
                  if (cover > topCover) {
                    topCover = cover;
                    topUv = uv;
                    topEdge = edge;
                  }
                } else if (rank > topRank) {
                  // A higher mark: the previous top becomes the mark under it.
                  if (topCover > underCover) {
                    underRank = topRank;
                    underCover = topCover;
                    underEdge = topEdge;
                    underSeed = topSeed;
                    underUv = topUv;
                  }
                  topRank = rank;
                  topCover = cover;
                  topEdge = edge;
                  topSeed = seed;
                  topUv = uv;
                } else if (cover > underCover) {
                  underRank = rank;
                  underCover = cover;
                  underEdge = edge;
                  underSeed = seed;
                  underUv = uv;
                }
              }
            } else {
              float taper = 1-smoothstep(markSpan*.28,markSpan*.5,travel);
              float radius = .5*pen*taper*(1-rough*.3+rough*.6*random);
              float coverage = 1-smoothstep(max(0,radius-.65*referenceScale),radius+.65*referenceScale,distance);
              float mark=coverage*taper*strength*keep;
              if(mark>ink) { ink=mark; colorSeed=seed; }
            }
          }
          q=next; previous=mid;
        }
      }
      if (paint) {
        slotCover[2*layer] = underCover;
        slotSeed[2*layer] = underSeed;
        slotShape[2*layer] = float4(underUv,underRank,underEdge);
        slotCover[2*layer+1] = topCover;
        slotSeed[2*layer+1] = topSeed;
        slotShape[2*layer+1] = float4(topUv,topRank,topEdge);
      }
    }
    if (paint) {
      float paintCover = 0;
      for (int k=0; k<6; ++k) {
        float cover = slotCover[k];
        if (cover <= 0) continue;
        // The brush system's procedural grain breaks up each stroke along its length.
        if (kTextured && textureAmount > 0) {
          float4 shape = slotShape[k];
          float grain = procedural(kGrainKind,shape.xy,shape.z*977.0,shape.w,.55);
          cover *= mix(1,grain,textureAmount);
        }
        cover = clamp(cover,0,1);
        painted = mix(painted,strokeColor(slotSeed[k]),cover);
        paintCover = 1-(1-paintCover)*(1-cover);
      }
      if (strokesOnly!=0) {
        // Strokes Only: transparent where no stroke paints, unpremultiplied
        // stroke color where they do.
        float3 under = (1-paintCover)*lightStraight(original,.00001);
        float3 strokes = paintCover>.00001 ? (painted-under)/paintCover : painted;
        return float4(max(strokes,float3(0))*paintCover*weight,original.a*paintCover);
      }
      return float4(painted*weight,original.a);
    }
    float3 pigment=inkMode==1 && ink>0 ? strokeColor(colorSeed) :
        inkMode==2 ? inkCustom.rgb : float3(0);
    float cover=clamp(ink,0,1)*(inkMode==2 ? clamp(inkCustom.a,0,1) : 1);
    if (strokesOnly!=0) {
      // Strokes Only: opaque artwork keeps its image with the strokes on top;
      // partly transparent areas (soft shadows, glows) keep only the strokes,
      // so their softness becomes hatching. A fully covered neighbor marks an
      // anti-aliased object edge, which keeps its coverage to stay smooth.
      float solid=0;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x)
        solid=max(solid,image.eval(p+float2(float(x),float(y))*1.5).a);
      float keep=mix(cover,1,smoothstep(.9,.99,solid));
      float3 color=mix(lightStraight(original,.00001),pigment,cover);
      return float4(color*weight*keep,original.a*keep);
    }
    return float4(mix(float3(1),pigment,cover)*weight,original.a);
  }
)";
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
sk_sp<SkImage> direction_image(SkSurface& target, const sk_sp<SkImage>& input,
    core::CrosshatchDirection mode, SceneDrawMetrics& metrics) {
  if(mode==core::CrosshatchDirection::rgb) return input;
  static const auto runtime=[] {
    const std::string code=std::string(kLightAlphaSksl)+signalSource+R"(
      uniform shader image; uniform int mode;
      float4 main(float2 p) {
        float4 c=image.eval(p);
        if(mode==8) return float4(float3(c.a),1);
        if(mode==4) {
          float3 v=hsv(displayRgb(c));
          float a=v.x*6.28318530718;
          return float4((float3(cos(a),sin(a),0)*v.y*.5+.5)*lightWeight(c,.00001),c.a);
        }
        return float4(float3(tone(c,mode))*lightWeight(c,.00001),c.a);
      }
    )";
    auto result=SkRuntimeEffect::MakeForShader(SkString(code.c_str()));
    if(!result.effect) std::fprintf(stderr,"Crosshatch channel: %s\n",result.errorText.c_str());
    return result.effect;
  }();
  if(!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime); builder.child("image")=raw(input);
  builder.uniform("mode")=static_cast<int>(mode);
  auto surface=target.makeSurface(working_surface_info(input->width(),input->height()));
  if(!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
  draw_paint_in_bands(*surface->getCanvas(), paint, input->width(), input->height(), "crosshatch.direction");
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

}
sk_sp<SkShader> crosshatch_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  // Following 0 without a Field keeps the authored angle in every pixel: the shader
  // never reads the guide, so its direction, tensor and smoothing passes are left out.
  const bool follows = effect.crosshatch.following > 0 ||
      std::ranges::any_of(effect.parameter_maps, [](const auto& map) { return map.property == "crosshatch.following"; });
  sk_sp<SkImage> guide;
  if (follows) {
    const auto direction=direction_image(target,input,effect.crosshatch.direction_source,metrics);
    if(!direction) return nullptr;
    guide = image_flow_guide(target,effect,bounds,scale,quality,direction,metrics,
        "crosshatch.scale",effect.crosshatch.scale);
    if (!guide) return nullptr;
  }
  const bool paint=effect.crosshatch.mode==core::CrosshatchMode::paint;
  // Texture kinds after None follow core::BrushTexture, which procedural() takes.
  static_assert(int(core::CrosshatchBrushTexture::grain)-1==int(core::BrushTexture::grain) &&
      int(core::CrosshatchBrushTexture::dry)-1==int(core::BrushTexture::dry) &&
      int(core::CrosshatchBrushTexture::crayon)-1==int(core::BrushTexture::crayon));
  // One program per Brush Texture, compiled on first use: a constant kind lets the
  // compiler drop the other grains, which keeps the GPU compile short. Hatch and
  // untextured Paint share the program without grain.
  const auto variant=paint ? static_cast<std::size_t>(effect.crosshatch.texture) : 0;
  static std::array<std::once_flag,core::crosshatch_names<core::CrosshatchBrushTexture>.size()> once;
  static std::array<sk_sp<SkRuntimeEffect>,core::crosshatch_names<core::CrosshatchBrushTexture>.size()> runtimes;
  if (variant>=runtimes.size()) return nullptr;
  std::call_once(once[variant],[variant] {
    const std::string constants="const bool kTextured="+std::string(variant>0 ? "true" : "false")+
        ";\nconst float kGrainKind="+std::to_string(variant>0 ? variant-1 : 0)+".0;\n";
    const std::string code=std::string(kLightAlphaSksl)+kBrushGrainSksl+signalSource+constants+source;
    auto result=SkRuntimeEffect::MakeForShader(SkString(code.c_str()));
    if (!result.effect) std::fprintf(stderr,"Crosshatch: %s\n",result.errorText.c_str());
    runtimes[variant]=result.effect;
  });
  const auto& runtime=runtimes[variant];
  if (!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = raw(input);
  builder.child("guide") = guide ? raw(guide) : SkShaders::Color(SK_ColorTRANSPARENT);
  constexpr std::array names{"lengthMap","", "widthMap","spacingMap","angleMap","followingMap","irregularityMap","clusteringMap","overlapMap","averagingMap",
      "brushWidthMap","detailMap","textureStrengthMap"};
  static_assert(names.size()==core::kCrosshatchParameters.size());
  for (std::size_t i=0;i<core::kCrosshatchParameters.size();++i) {
    if (i==1) continue; // Flow Scale was consumed by the shared analysis pass.
    const auto& spec=core::kCrosshatchParameters[i];
    auto parameter=effect_parameter(effect,spec.property,effect.crosshatch.*spec.member,bounds,scale,
        i==0 || i==2 || i==3 || i==9 || i==10 ? scale : 1.);
    if (!parameter) return nullptr;
    builder.child(names[i])=std::move(parameter);
  }
  builder.uniform("paintMode")=paint?1:0;
  builder.uniform("inkMode")=static_cast<int>(effect.crosshatch.ink_color);
  builder.uniform("strokesOnly")=effect.crosshatch.strokes_only?1:0;
  const auto custom=working_color(effect.crosshatch.ink_custom);
  builder.uniform("inkCustom")=std::array<float,4>{custom.fR,custom.fG,custom.fB,custom.fA};
  builder.uniform("toneMode")=static_cast<int>(effect.crosshatch.tone_source);
  builder.uniform("toneInvert")=effect.crosshatch.tone_invert?1:0;
  builder.uniform("directionInvert")=effect.crosshatch.direction_invert?1:0;
  const auto& grid=effect.crosshatch_motion;
  const auto b=effect.crosshatch_image_bounds;
  const bool motion=grid && grid->accumulated && grid->width && grid->height && b.width>0 && b.height>0 &&
      effect.crosshatch.anchoring!=core::CrosshatchAnchoring::object;
  auto flow=motion && effect.crosshatch.anchoring==core::CrosshatchAnchoring::optical_flow ? optical_flow_grid_shader(grid,core::OpticalFlowVectors::inverse) : nullptr;
  builder.child("motion")=flow ? flow : SkShaders::Color(SK_ColorTRANSPARENT);
  auto forward=flow && (paint || effect.crosshatch.ink_color==core::CrosshatchInk::sample_image) ?
      optical_flow_grid_shader(grid,core::OpticalFlowVectors::forward) : nullptr;
  builder.child("forwardMotion")=forward ? forward : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("hasForward")=forward?1:0;
  builder.uniform("motionMode")=motion ? (effect.crosshatch.anchoring==core::CrosshatchAnchoring::optical_flow && flow ? 2 : 1) : 0;
  const float imageBounds[]{float(b.x),float(b.y),float(b.width),float(b.height)};
  const float gridSize[]{motion?float(grid->width):1.f,motion?float(grid->height):1.f};
  const std::array<float,6> camera=motion?grid->accumulated_similarity:std::array<float,6>{};
  builder.uniform("imageBounds").set(imageBounds,4);
  builder.uniform("gridSize").set(gridSize,2);
  builder.uniform("camera").set(camera.data(),4);
  builder.uniform("cameraCenter").set(camera.data()+4,2);
  builder.uniform("pixelScale")=float(scale);
  const float origin[]{float(bounds.x*scale),float(bounds.y*scale)};
  builder.uniform("origin").set(origin,2);
  builder.uniform("steps")=quality==core::EvaluationQuality::interactive ? 12 :
      quality==core::EvaluationQuality::preview ? 20 : 32;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
