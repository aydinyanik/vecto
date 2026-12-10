// Inverse raster sampling with the authored Resampling; Fields are sampled at
// undistorted output positions.
sk_sp<SkShader> transform_effect_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, const sk_sp<SkImage>& input) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader image;
    uniform shader positionX; uniform shader positionY; uniform shader rotation;
    uniform shader scaleX; uniform shader scaleY;
    uniform shader pivotX; uniform shader pivotY;
    uniform float2 origin; uniform float2 frame;
    uniform float4 domain;
    uniform int linked; uniform int edge; uniform int antiAlias;
    // Where output p samples, before edge handling; far negative where it samples nothing.
    float2 locate(float2 p) {
      const float2 nothing=float2(-1e9);
      if (p.x<domain.x || p.y<domain.y || p.x>=domain.z || p.y>=domain.w) return nothing;
      float2 s=float2(scaleX.eval(p).r,scaleY.eval(p).r);
      if (linked!=0) s.y=s.x;
      // A collapsed axis has zero area. Never divide through zero or clamp away
      // the sign: negative scales intentionally flip the incoming artwork.
      if (abs(s.x)<.000001 || abs(s.y)<.000001) return nothing;
      float2 pivot=origin+frame*.5+float2(pivotX.eval(p).r,pivotY.eval(p).r);
      float2 q=p-pivot-float2(positionX.eval(p).r,positionY.eval(p).r);
      float a=rotation.eval(p).r;
      q=float2(cos(a)*q.x+sin(a)*q.y,-sin(a)*q.x+cos(a)*q.y)/s+pivot-origin;
      if (edge==0 && (q.x<0 || q.y<0 || q.x>=frame.x || q.y>=frame.y)) return nothing;
      return q;
    }
    half4 read(float2 q) {
      if (q.x<-1e8) return half4(0);
      if (edge==2) q=mod(q,frame);
      else if (edge==3) q=frame-abs(mod(q,2*frame)-frame);
      q=clamp(q,float2(.5),max(float2(.5),frame-.5));
      // Cubic and Lanczos lobes can overshoot coverage; repeated passes must not feed
      // that back, so alpha stays in [0,1]. Colour is linear working space: negative
      // and HDR channels are authored values and pass through unchanged.
      half4 c=image.eval(origin+q);
      return half4(c.rgb,saturate(c.a));
    }
    half4 main(float2 p) {
      if (antiAlias==0) return read(locate(p));
      // Anti-aliasing: extra samples only where neighbouring positions in this pixel read far
      // apart (a tear in a Field, a cut edge, strong minification). Smooth areas keep one
      // sample, so they cost little and stay exactly as sharp. Standard 8x positions.
      float2 a=locate(p+float2(1,-3)/16), b=locate(p+float2(-1,3)/16);
      float2 c=locate(p+float2(5,1)/16), d=locate(p+float2(-3,-5)/16);
      float2 span=max(max(a,b),max(c,d))-min(min(a,b),min(c,d));
      if (span.x<1.5 && span.y<1.5) return read(locate(p));
      return (read(a)+read(b)+read(c)+read(d)+read(locate(p+float2(-5,5)/16))+read(locate(p+float2(-7,-1)/16))+
              read(locate(p+float2(3,7)/16))+read(locate(p+float2(7,-7)/16)))*.125;
    }
  )");
  if (!effect.transform_source_bounds.empty()) source_bounds=effect.transform_source_bounds;
  if (!runtime || !input || source_bounds.empty()) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  const auto& t=effect.transform;
  const auto bind=[&](const char* child,const char* property,double value,double multiplier=1.) {
    auto shader=effect_parameter(effect,property,value,bounds,scale,multiplier);
    if (!shader) return false;
    builder.child(child)=std::move(shader); return true;
  };
  if (!bind("positionX","transform.position_x",t.position_x,scale) ||
      !bind("positionY","transform.position_y",t.position_y,scale) ||
      !bind("rotation","transform.rotation",t.rotation,0.017453292519943295) ||
      !bind("scaleX","transform.scale_x",t.scale_x) ||
      !bind("scaleY","transform.scale_y",t.scale_y) ||
      !bind("pivotX","transform.pivot_x",t.pivot_x,scale) ||
      !bind("pivotY","transform.pivot_y",t.pivot_y,scale)) return nullptr;
  builder.child("image")=resampled_image_shader(input,t.resampling,SkTileMode::kDecal);
  builder.uniform("origin")=SkV2{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("frame")=SkV2{float(source_bounds.width*scale),float(source_bounds.height*scale)};
  // Wrap keeps the incoming stage's rectangle and folds exposed samples back into it.
  const auto domain=t.wrap ? source_bounds :
      effect.transform_output_bounds.empty() ? bounds : effect.transform_output_bounds;
  builder.uniform("domain")=SkV4{float((domain.x-bounds.x)*scale),float((domain.y-bounds.y)*scale),
      float((domain.x+domain.width-bounds.x)*scale),float((domain.y+domain.height-bounds.y)*scale)};
  builder.uniform("linked")=t.uniform_scale?1:0;
  builder.uniform("edge")=t.wrap ? int(core::RasterTransformEdge::repeat) : int(t.edge);
  builder.uniform("antiAlias")=t.anti_alias?1:0;
  return builder.makeShader();
}
