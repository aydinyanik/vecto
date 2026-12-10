#include "skia_surface_source.inc"

sk_sp<SkShader> surface_map_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,core::Rect source_bounds,double scale,core::EvaluationQuality quality,
    const sk_sp<SkImage>& input,const sk_sp<SkShader>& backdrop,SceneDrawMetrics& metrics,GraphSideImages graph_sides) {
  static const auto runtime=effect_field_runtime((std::string(kColorAdjustmentMath)+R"(
    uniform shader image;uniform shader normals;uniform shader sourceImage;uniform shader reflectionImage;
    uniform shader response;uniform shader thickness;uniform shader heightStrength;uniform shader ior;
    uniform shader dispersion;uniform shader roughness;uniform shader reflectionAmount;
    uniform shader rotation;uniform shader sourceScale;uniform shader offsetX;uniform shader offsetY;
    uniform shader reflectionRotation;uniform shader reflectionScale;uniform shader reflectionOffsetX;uniform shader reflectionOffsetY;
    uniform float2 center;uniform float2 extent;uniform float2 sourceExtent;uniform float2 reflectionExtent;uniform float2 flip;
    uniform float rasterScale;uniform float ySign;
    uniform int mode;uniform int objectSource;uniform int hasReflection;uniform int taps;
    float2 rotatePoint(float2 q,float angle) {
      float c=cos(angle),s=sin(angle);return float2(c*q.x+s*q.y,-s*q.x+c*q.y);
    }
    float2 sourcePoint(float2 q,float2 p) {
      q-=center+float2(offsetX.eval(p).r,offsetY.eval(p).r)*rasterScale;
      q=rotatePoint(q,rotation.eval(p).r*.01745329252)*flip/max(.01,sourceScale.eval(p).r)+center;
      return objectSource!=0?(q-center)/sourceExtent+.5:q;
    }
    float4 sourceSample(float2 q,float2 p) {return float4(sourceImage.eval(sourcePoint(q,p)));}
    float4 frosted(float2 q,float2 p,float radius) {
      if (radius<=.01) return sourceSample(q,p);
      float4 sum=float4(0);
      // Deterministic, symmetric disk quadrature: no temporal noise or alpha blur.
      for (int i=0;i<24;++i) {
        if (i>=taps) break;
        float r=sqrt((float(i)+.5)/float(taps))*radius,angle=float(i)*2.3999632297;
        float2 delta=float2(cos(angle),sin(angle))*r;
        sum+=sourceSample(q+delta,p)+sourceSample(q-delta,p);
      }
      return sum/(2*float(taps));
    }
    float2 refracted(float3 normal,float index,float distance) {
      float3 ray=refract(float3(0,0,-1),normal,1/max(1,index));
      return float2(ray.x,-ray.y)/max(.0001,-ray.z)*distance;
    }
    half4 main(float2 p) {
      float coverage=image.eval(p).a;if (coverage<=0) return half4(0);
      float4 data=float4(normals.eval(p));float3 rgb=data.a>0?data.rgb/data.a:float3(0,0,1);
      float3 n=2*float3(encode(rgb.r),encode(rgb.g),encode(rgb.b))-1;
      n.y*=ySign;n.z=max(n.z,.0001);
      if (mode==0) n.xy*=max(0,heightStrength.eval(p).r);
      n=normalize(n);
      float amount=clamp(reflectionAmount.eval(p).r,0,1);
      float weight=clamp(response.eval(float2((1-n.z)*511+.5,.5)).r,0,1)*amount;
      if (mode!=0) {
        float2 q=center+float2(n.x,-n.y)*min(extent.x,extent.y)*.5;
        return half4(frosted(q,p,max(0,roughness.eval(p).r)*rasterScale)*coverage*weight);
      }
      float index=clamp(ior.eval(p).r,1,3),distance=max(0,thickness.eval(p).r)*rasterScale;
      float radius=max(0,roughness.eval(p).r)*rasterScale;
      float4 transmitted=frosted(p+refracted(n,index,distance),p,radius);
      float spread=clamp(dispersion.eval(p).r,0,1)*.15*(index-1);
      if (spread>0 && distance>0) {
        float4 red=frosted(p+refracted(n,index-spread,distance),p,radius);
        float4 blue=frosted(p+refracted(n,index+spread,distance),p,radius);
        // Combine in premultiplied space; transparent samples never leak RGB.
        transmitted=float4(red.r,transmitted.g,blue.b,max(red.a,max(transmitted.a,blue.a)));
      }
      if (hasReflection!=0 && weight>0) {
        float2 q=float2(n.x,-n.y)*min(extent.x,extent.y)*.5-float2(reflectionOffsetX.eval(p).r,reflectionOffsetY.eval(p).r)*rasterScale;
        q=rotatePoint(q,reflectionRotation.eval(p).r*.01745329252)/max(.01,reflectionScale.eval(p).r);
        float4 reflected=float4(reflectionImage.eval(q/reflectionExtent+.5));
        transmitted=mix(transmitted,reflected,weight);
      }
      return half4(transmitted*coverage);
    }
  )").c_str());
  if (!runtime || !input) return {};
  const auto& s=effect.surface_map;
  const auto original=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  // Images wired in an FX Graph fill their frames like captured sources (their scenes are not captured).
  const auto wired_source=graph_side_image(effect,graph_sides,"surface_map.source_object");
  const auto wired_reflection=graph_side_image(effect,graph_sides,"surface_map.reflection_object");
  if (s.source==core::SurfaceMapSource::object && !effect.surface_scene && !wired_source.wired) return original;
  auto normals=original;
  if (s.mode==core::SurfaceMapMode::refraction) {
    core::EvaluatedEffect normal;normal.normal_map.strength=1;normal.normal_map.radius=s.smoothing;
    normals=normal_map_shader(target,normal,scale,input,metrics);if (!normals) return {};
  }
  auto source=backdrop;
  if (s.source==core::SurfaceMapSource::object && wired_source.wired) {
    source=surface_source_shader(wired_source.image,s.edge);
  } else if (s.source==core::SurfaceMapSource::object) {
    const auto image=surface_source_image(target,effect.surface_scene,effect.surface_origin,{s.frame_width,s.frame_height},quality,metrics);
    if (!image) return {};source=surface_source_shader(image,s.edge);
  }
  if (!source) return {};
  const bool refraction=s.mode==core::SurfaceMapMode::refraction;
  const auto reflection=refraction && wired_reflection.wired ? wired_reflection.image
      : refraction && effect.surface_reflection_scene
      ?surface_source_image(target,effect.surface_reflection_scene,effect.surface_reflection_origin,
          {s.reflection_frame_width,s.reflection_frame_height},quality,metrics):nullptr;
  if (refraction && !wired_reflection.wired && effect.surface_reflection_scene && !reflection) return {};
  const auto response=surface_response_shader(s.response);if (!response) return {};
  SkRuntimeEffectBuilder b(runtime);
  b.child("image")=original;b.child("normals")=normals;b.child("sourceImage")=source;
  b.child("reflectionImage")=surface_source_shader(reflection,s.edge);b.child("response")=response;
  const auto field=[&](const char* uniform,const char* name,double value) {
    b.child(uniform)=effect_parameter(effect,std::string("surface_map.")+name,value,bounds,scale);
  };
  field("thickness","thickness",s.thickness);field("heightStrength","height_strength",s.height_strength);
  field("ior","ior",s.ior);field("dispersion","dispersion",s.dispersion);field("roughness","roughness",s.roughness);
  field("reflectionAmount","reflection_amount",s.reflection_amount);field("rotation","rotation",s.rotation);
  field("sourceScale","scale",s.scale);field("offsetX","offset_x",s.offset_x);field("offsetY","offset_y",s.offset_y);
  field("reflectionRotation","reflection_rotation",s.reflection_rotation);field("reflectionScale","reflection_scale",s.reflection_scale);
  field("reflectionOffsetX","reflection_offset_x",s.reflection_offset_x);field("reflectionOffsetY","reflection_offset_y",s.reflection_offset_y);
  b.uniform("center")=SkV2{float((source_bounds.x+source_bounds.width*.5-bounds.x)*scale),float((source_bounds.y+source_bounds.height*.5-bounds.y)*scale)};
  b.uniform("extent")=SkV2{float(std::max(1.,source_bounds.width*scale)),float(std::max(1.,source_bounds.height*scale))};
  const auto framed=[&](double width,double height) {
    const auto fit=std::max(source_bounds.width/width,source_bounds.height/height)*scale;
    return SkV2{float(std::max(1.,width*fit)),float(std::max(1.,height*fit))};
  };
  b.uniform("sourceExtent")=framed(s.frame_width,s.frame_height);
  b.uniform("reflectionExtent")=framed(s.reflection_frame_width,s.reflection_frame_height);
  b.uniform("flip")=SkV2{s.flip_x?-1.f:1.f,s.flip_y?-1.f:1.f};b.uniform("rasterScale")=float(scale);
  b.uniform("ySign")=s.mode==core::SurfaceMapMode::reflection && s.convention==core::NormalMapConvention::directx?-1.f:1.f;
  b.uniform("mode")=s.mode==core::SurfaceMapMode::refraction?0:1;b.uniform("objectSource")=int(s.source==core::SurfaceMapSource::object);
  b.uniform("hasReflection")=int(bool(reflection));b.uniform("taps")=quality==core::EvaluationQuality::final?24:quality==core::EvaluationQuality::preview?12:6;
  return b.makeShader();
}
