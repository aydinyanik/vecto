// Bounded GPU-only jump flood. Two float-data surfaces and the filtered relief
// pyramid share 16 MiB; final shading runs at the ordinary FX raster scale.
// Coordinates are data, never color-managed, filtered or read back to the CPU.
// BevelDistanceImage is declared in skia_bevel_distance.hpp.
BevelDistanceImage bevel_distance_image(SkSurface& target,const sk_sp<SkImage>& mask,
    bool filtered,SceneDrawMetrics& metrics,double pixel_budget,double max_distance,bool refine_contour) {
  static const auto seed_runtime=effect_field_runtime(R"(
    uniform shader mask; uniform int filteredRelief;
    float alpha(float2 p) { return float(mask.eval(p).a); }
    float4 main(float2 p) {
      float a=alpha(p);
      if(a<.0001) return float4(0);
      float left=alpha(p-float2(1,0)), right=alpha(p+float2(1,0));
      float top=alpha(p-float2(0,1)), bottom=alpha(p+float2(0,1));
      if(min(min(left,right),min(top,bottom))>=.0001) return float4(0);
      float2 normal=float2(right-left,bottom-top);
      float lengthN=length(normal);
      normal=lengthN>.0001 ? normal/lengthN : float2(1,0);
      float peak=max(a,max(max(left,right),max(top,bottom)));
      peak=max(peak,alpha(p+normal*2));
      float2 boundary=p-normal*(a/max(peak,.0001)-.5);
      // Filtered relief needs a phase-stable contour before height differentiation.
      // Its bilinear AA fringe is wider than a unit ramp, so localize half coverage
      // relative to the fill opacity instead of treating alpha-.5 as a distance.
      float low=-2,high=2,target=peak*.5;
      if(filteredRelief!=0 && alpha(p+normal*low)<=target && alpha(p+normal*high)>=target) {
        for(int i=0;i<8;++i) {
          float middle=(low+high)*.5;
          if(alpha(p+normal*middle)<target) low=middle;else high=middle;
        }
        boundary=p+normal*((low+high)*.5);
      }
      float2 coarse=floor(boundary/8), fine=boundary/8-coarse;
      // Portable F16 render targets: retain subpixel seeds with split coordinates.
      // Alpha stays in [.5,1] for valid seeds; zero denotes an empty cell.
      return float4(coarse/512,fine.x,.5+fine.y*.5);
    }
  )");
  static const auto flood_runtime=effect_field_runtime(R"(
    uniform shader seeds; uniform float jump; uniform float2 extent;
    float2 position(float4 seed) {return (seed.rg*512+float2(seed.b,(seed.a-.5)*2))*8;}
    float4 main(float2 p) {
      float4 best=seeds.eval(p);float2 v=position(best)-p;float d=best.a>0 ? dot(v,v) : 1e20;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 q=p+float2(x,y)*jump;
        if(q.x<0 || q.y<0 || q.x>=extent.x || q.y>=extent.y) continue;
        float4 candidate=seeds.eval(q);
        float2 offset=position(candidate)-p;float distance=dot(offset,offset);
        if(candidate.a>0 && distance<d) {d=distance;best=candidate;}
      }
      return best;
    }
  )");
  if (!mask || !seed_runtime || !flood_runtime) return {};
  pixel_budget=std::max(1.,pixel_budget);
  float scale=float(std::min(1.,std::sqrt(pixel_budget/(double(mask->width())*mask->height()))));
  int width=std::max(1,int(std::floor(mask->width()*scale)));
  int height=std::max(1,int(std::floor(mask->height()*scale)));
  if(filtered) {
    // Reserve the complete reduction chain, including very thin images where
    // its area approaches a full plane rather than the usual one-third plane.
    const auto storage=[](int w,int h) {
      double pixels=2.0*w*h;
      while(w>1 || h>1) {w=std::max(1,w/2);h=std::max(1,h/2);pixels+=double(w)*h;}
      return pixels;
    };
    while(storage(width,height)>2*pixel_budget) {
      scale*=float(std::sqrt(2*pixel_budget/storage(width,height))*.999);
      width=std::max(1,int(std::floor(mask->width()*scale)));
      height=std::max(1,int(std::floor(mask->height()*scale)));
    }
  }
  const auto info=working_info(width,height);
  auto first=target.makeSurface(info), second=target.makeSurface(info);
  if (!first || !second) {SkDebugf("Bevel distance surfaces unavailable (%d x %d).\n",width,height);return {};}
  metrics.effect_surface_allocations+=2;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,
      std::size_t(width)*std::size_t(height)*8);
  SkRuntimeShaderBuilder seed(seed_runtime);
  seed.uniform("filteredRelief")=int(filtered || refine_contour);
  const auto matrix=SkMatrix::Scale(scale,scale);
  seed.child("mask")=mask->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear),&matrix);
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(seed.makeShader());
  first->getCanvas()->drawPaint(paint);++metrics.draw_calls;
  int jump=1;
  while (jump<std::max(width,height)) jump*=2;
  if (max_distance>0) {
    // Jumps J..1 carry a seed up to 2J-1 texels, so the first jump only needs
    // the next power of two at or above the requested range.
    int bounded=1;
    while (bounded<max_distance*scale+2) bounded*=2;
    jump=std::min(jump,bounded*2);
  }
  for (jump/=2;jump>=1;jump/=2) {
    SkRuntimeShaderBuilder flood(flood_runtime);
    flood.uniform("jump")=float(jump);
    flood.uniform("extent")=SkV2{float(width),float(height)};
    flood.child("seeds")=first->makeImageSnapshot()->makeRawShader(
        SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
    paint.setShader(flood.makeShader());
    second->getCanvas()->drawPaint(paint);++metrics.draw_calls;
    std::swap(first,second);
  }
  return {first->makeImageSnapshot(),scale,std::move(second),std::move(first)};
}
