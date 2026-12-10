// Emission uses Projected Shadow's owner-local projection and GPU penumbra sweep.
// Explicit Mask occluders provide blocker coverage; no scene siblings are sampled.
sk_sp<SkShader> light_rays_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,core::Rect source,double scale,core::EvaluationQuality quality,
    const sk_sp<SkImage>& input,const sk_sp<SkImage>& occluders,SceneDrawMetrics& metrics) {
  if(!input || source.empty()) return {};
  static const auto runtime=effect_field_runtime(R"(
    uniform shader image; uniform shader blockers; uniform shader noise;
    uniform shader radius; uniform shader intensity;
    uniform float4 projection; uniform float4 sourceFrame;
    uniform float pixelScale; uniform float cone; uniform float spreadSlope;
    uniform float density; uniform float sharpness; uniform float variation;
    uniform float coreSize; uniform float coreIntensity;
    uniform int point;
    float2 coordinates(float2 p) {
      float2 d=p-projection.xy;float2 side=float2(projection.w,-projection.z);
      return float2(dot(d,side),dot(d,projection.zw));
    }
    float pattern(float coordinate) {
      float regular,n;
      if(point!=0) {
        float angle=coordinate;
        float count=floor(density);
        regular=mix(.5+.5*cos(count*angle),.5+.5*cos((count+1)*angle),fract(density));
        n=noise.eval(float2(cos(angle),sin(angle))*density/6.2831853+float2(31,47)).r;
      } else {
        float x=coordinate*density;
        regular=.5+.5*cos(6.2831853*x);n=noise.eval(float2(x,47)).r;
      }
      return pow(clamp(mix(regular,n,variation),0,1),mix(1,12,sharpness));
    }
    float4 main(float2 p) {
      float2 q=coordinates(p);float distance=point!=0?length(q):q.y;
      float sigma=max(radius.eval(p).r*pixelScale,0)+max(distance,0)*spreadSlope/3;
      float angle=atan(q.x,q.y);float gate;
      if(point!=0) {
        float feather=max(.001,3*sigma/max(distance,1));
        gate=cone>=6.28318?1:1-smoothstep(max(0,cone*.5-feather),cone*.5+feather,abs(angle));
      } else gate=1-smoothstep(max(0,sourceFrame.z*.5-3*sigma),sourceFrame.z*.5+max(3*sigma,.001),abs(q.x));
      // Filter in the emission coordinate, not by displacing output positions.
      // A Point beam keeps exactly the same angle at every distance from origin.
      float coordinate=point!=0?angle:q.x/max(sourceFrame.z,1);
      float blur=point!=0?atan(max(radius.eval(p).r*pixelScale,0)/max((sourceFrame.z+sourceFrame.w)*.25,1))+spreadSlope/3:sigma/max(sourceFrame.z,1);
      float beam=(pattern(coordinate-2*blur)+4*pattern(coordinate-blur)+6*pattern(coordinate)+4*pattern(coordinate+blur)+pattern(coordinate+2*blur))/16;
      // The projected emission already owns per-source Reach, Fade and color.
      float energy=beam*gate;
      if(coreSize>0) energy+=coreIntensity*exp(-.5*distance*distance/(coreSize*coreSize))*gate;
      energy*=max(intensity.eval(p).r,0)*(1-clamp(blockers.eval(p).a,0,1));
      float4 color=image.eval(p);
      return float4(color.rgb*energy,color.a*min(energy,1));
    }
  )");
  if(!runtime) return {};
  const auto layout=core::light_ray_projection(effect,source);
  // Reuse the projected source sweep as well as the blocker sweep. Every color
  // mode consumes the source's actual alpha; an empty shape emits nothing.
  auto emission_surface=target.makeSurface(working_surface_info(input->width(),input->height()));if(!emission_surface) return {};
  ++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(input->width())*input->height()*working_surface_bytes_per_pixel());
  auto projection=effect;projection.projected_source_bounds=source;
  const auto softness=effect_parameter(effect,"blur_radius",effect.blur_radius,bounds,scale);
  emission_surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  if(!draw_silhouette_shadow(*emission_surface->getCanvas(),projection,input,bounds,scale,quality,metrics,softness,true)) return {};
  const auto emission=emission_surface->makeImageSnapshot();
  sk_sp<SkImage> swept;
  if(occluders) {
    auto surface=target.makeSurface(working_surface_info(input->width(),input->height()));if(!surface) return {};
    ++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(input->width())*input->height()*working_surface_bytes_per_pixel());
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    if(!draw_silhouette_shadow(*surface->getCanvas(),projection,occluders,bounds,scale,quality,metrics,softness)) return {};
    swept=surface->makeImageSnapshot();
  }
  core::ScalarNoiseSettings settings;settings.w=effect.rays_evolution;settings.frequency=1;
  auto noise=scalar_noise_shader(settings,{},quality,{.001,0},{0,.001});
  if(!noise) return {};
  SkRuntimeShaderBuilder b(runtime);b.child("image")=mask_image_shader(emission);b.child("blockers")=mask_image_shader(swept);
  b.child("noise")=std::move(noise);
  b.child("radius")=effect_parameter(effect,"blur_radius",effect.blur_radius,bounds,scale);
  b.child("intensity")=effect_parameter(effect,"light_intensity",effect.light_intensity,bounds,scale);
  b.uniform("projection")=SkV4{float((layout.origin.x-bounds.x)*scale),float((layout.origin.y-bounds.y)*scale),float(layout.direction.x),float(layout.direction.y)};
  b.uniform("sourceFrame")=SkV4{float((source.x+source.width*.5-bounds.x)*scale),float((source.y+source.height*.5-bounds.y)*scale),float(source.width*scale),float(source.height*scale)};
  b.uniform("pixelScale")=float(scale);
  b.uniform("cone")=float(effect.rays_cone*std::numbers::pi/180);b.uniform("spreadSlope")=float(layout.spread_slope);
  b.uniform("density")=float(effect.rays_density);b.uniform("sharpness")=float(effect.rays_sharpness);b.uniform("variation")=float(effect.rays_variation);
  b.uniform("coreSize")=float(effect.rays_core_size*scale);b.uniform("coreIntensity")=float(effect.rays_core_intensity);
  b.uniform("point")=int(effect.projected_perspective);
  return b.makeShader();
}
