// Select a bounded, owner-space grid of bright points on the actual source.
// The existing boundary JFA snaps cells to thin strokes without CPU sampling.
struct StreakEmitters { sk_sp<SkImage> colors,lengths; };
StreakEmitters streak_emitters(SkSurface& target,const sk_sp<SkImage>& input,
    const core::EvaluatedEffect& effect,core::Rect bounds,double scale,SkRect source,
    double support,SceneDrawMetrics& metrics) {
  static const char* encoding=R"(
    float2 position(float4 s) {return (s.rg*512+float2(s.b,(s.a-.5)*2))*8;}
    float4 pack(float2 p) {float2 coarse=floor(p/8),fine=p/8-coarse;return float4(coarse/512,fine.x,.5+fine.y*.5);}
  )";
  static const auto select=effect_field_runtime((std::string(encoding)+R"(
    uniform shader image; uniform shader seeds;
    uniform float2 origin; uniform float spacing; uniform float gridScale;
    float4 main(float2 p) {
      float2 corner=origin+floor(p)*spacing,center=corner+spacing*.5,emitter=center;
      if(image.eval(center).a<.0001) {
        float4 seed=seeds.eval(center);if(seed.a<=0) return float4(0);
        emitter=position(seed)/gridScale;
      }
      if(any(lessThan(emitter,corner)) || any(greaterThanEqual(emitter,corner+spacing))) return float4(0);
      return pack(emitter);
    }
  )").c_str());
  static const auto separate=effect_field_runtime((std::string(encoding)+R"(
    uniform shader cells; uniform float spacing; uniform float2 extent;
    float4 main(float2 p) {
      float4 seed=cells.eval(p);if(seed.a<=0) return float4(0);
      float2 point=position(seed);float priority=p.y*extent.x+p.x;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 q=p+float2(x,y);if(any(lessThan(q,float2(0))) || any(greaterThanEqual(q,extent))) continue;
        float4 other=cells.eval(q);float2 delta=point-position(other);
        if(other.a>0 && q.y*extent.x+q.x<priority && dot(delta,delta)<.3025*spacing*spacing) return float4(0);
      }
      return seed;
    }
  )").c_str());
  static const auto spots=effect_field_runtime((std::string(encoding)+R"(
    uniform shader cells; uniform shader image; uniform shader radius;
    uniform float2 origin; uniform float spacing; uniform float width; uniform float support; uniform int moments;
    float4 main(float2 p) {
      float2 cell=floor((p-origin)/spacing)+.5;float4 result=float4(0);
      float variance=width*width+1.0/12.0;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float4 seed=cells.eval(cell+float2(x,y));if(seed.a<=0) continue;
        float2 emitter=position(seed),delta=p-emitter;float d=dot(delta,delta)/variance;
        if(d>36) continue;
        float4 color=float4(0);
        for(int sy=-1;sy<=1;++sy) for(int sx=-1;sx<=1;++sx) {
          float4 c=image.eval(emitter+float2(sx,sy));if(c.a>color.a) color=c;
        }
        float coverage=exp(-.5*d)*width*width/variance;
        if(moments!=0) {
          float weight=max(color.a,max(max(color.r,color.g),color.b));
          color=float4(weight*clamp(radius.eval(emitter).r/max(support,.000001),0,1),weight,0,1);
        }
        result=max(result,color*coverage);
      }
      return result;
    }
  )").c_str());
  if(!select || !separate || !spots) return {};
  auto distance=bevel_distance_image(target,input,true,metrics);if(!distance.image) return {};
  const double spacing=std::max(effect.streaks_spacing*scale,double(std::max(source.width(),source.height()))/510);
  const double ox=std::floor((source.left()+bounds.x*scale)/spacing)*spacing-bounds.x*scale;
  const double oy=std::floor((source.top()+bounds.y*scale)/spacing)*spacing-bounds.y*scale;
  const int w=std::max(1,int(std::ceil((source.right()-ox)/spacing))),h=std::max(1,int(std::ceil((source.bottom()-oy)/spacing)));
  const auto surface=[&](int width,int height) {
    auto out=target.makeSurface(working_surface_info(width,height));if(out) {
      ++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(width)*height*working_surface_bytes_per_pixel());
    }return out;
  };
  auto grid=surface(w,h),filtered=surface(w,h);if(!grid || !filtered) return {};
  const auto draw=[&](SkSurface& out,SkRuntimeShaderBuilder& builder) {
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());if(!paint.getShader()) return false;
    out.getCanvas()->drawPaint(paint);++metrics.draw_calls;return true;
  };
  SkRuntimeShaderBuilder seed(select);seed.child("image")=mask_image_shader(input);
  seed.child("seeds")=distance.image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kNearest),SkMatrix::Scale(1/distance.scale,1/distance.scale));
  seed.uniform("origin")=SkV2{float(ox),float(oy)};seed.uniform("spacing")=float(spacing);seed.uniform("gridScale")=distance.scale;
  if(!draw(*grid,seed)) return {};
  SkRuntimeShaderBuilder filter(separate);filter.child("cells")=grid->makeImageSnapshot()->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kNearest));
  filter.uniform("spacing")=float(spacing);filter.uniform("extent")=SkV2{float(w),float(h)};if(!draw(*filtered,filter)) return {};
  SkRuntimeShaderBuilder spot(spots);spot.child("cells")=filtered->makeImageSnapshot()->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kNearest));
  spot.child("image")=mask_image_shader(input);spot.child("radius")=effect_parameter(effect,"blur_radius",effect.blur_radius,bounds,scale);
  spot.uniform("origin")=SkV2{float(ox),float(oy)};spot.uniform("spacing")=float(spacing);
  spot.uniform("width")=float(effect.streaks_spacing*effect.streaks_width*scale/2.354820045);spot.uniform("support")=float(support);
  StreakEmitters result;
  for(int channel=0;channel<2;++channel) {
    auto out=surface(input->width(),input->height());if(!out) return {};
    spot.uniform("moments")=channel;if(!draw(*out,spot)) return {};
    (channel?result.lengths:result.colors)=out->makeImageSnapshot();
  }
  return result;
}
