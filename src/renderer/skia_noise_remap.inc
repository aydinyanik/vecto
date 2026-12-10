// The canonical signed Bezier profile is evaluated on the GPU from its authored
// points and handles. No sampled curve or material pixels are generated here.
ParameterTextureCache<core::SplineProfilePoint>& noise_remap_cache() {
  return render_caches().get<ParameterTextureCache<core::SplineProfilePoint>>();
}

constexpr std::string_view noise_remap_source() noexcept {
  return R"(
    uniform float remapCount;
    uniform shader remapData;
    float remapPosition(float i) {
      return parameterValue(remapData.eval(float2(i*4.0+0.5,0.5)));
    }
    float4 remapPoint(float i) {
      return float4(remapPosition(i),parameterValue(remapData.eval(float2(i*4.0+1.5,0.5))),0.0,0.0);
    }
    float4 remapHandles(float i) {
      float x=i*4.0+0.5;
      return float4(parameterValue(remapData.eval(float2(x,1.5))),
          parameterValue(remapData.eval(float2(x+1.0,1.5))),
          parameterValue(remapData.eval(float2(x+2.0,1.5))),
          parameterValue(remapData.eval(float2(x+3.0,1.5))));
    }
    float remapNoise(float position) {
      if (remapCount<2.0) return position;
      float4 first=remapPoint(0.0), last=remapPoint(remapCount-1.0);
      if (position<=first.x) return clamp(first.y*0.5+0.5,0.0,1.0);
      if (position>=last.x) return clamp(last.y*0.5+0.5,0.0,1.0);
      float low=1.0, high=remapCount-1.0;
      for (int i=0;i<6;i++) {
        if (low<high) {
          float middle=floor((low+high)*0.5);
          if (remapPosition(middle)<position) low=middle+1.0; else high=middle;
        }
      }
      float4 start=remapPoint(low-1.0), end=remapPoint(low);
      float4 startHandles=remapHandles(low-1.0), endHandles=remapHandles(low);
      float span=end.x-start.x;
      if (span<=0.0) return clamp(end.y*0.5+0.5,0.0,1.0);
      float x=clamp((position-start.x)/span,0.0,1.0), t=x;
      float c=3.0*startHandles.z/span;
      float b=3.0*(1.0+endHandles.x/span)-2.0*c;
      float a=1.0-b-c;
      low=0.0; high=1.0;
      for (int i=0;i<24;i++) {
        float error=((a*t+b)*t+c)*t-x;
        if (error==0.0) break;
        if (error<0.0) low=t; else high=t;
        float derivative=(3.0*a*t+2.0*b)*t+c;
        float next=(low+high)*0.5;
        if (i<8 && derivative>0.0) {
          float candidate=t-error/derivative;
          if (candidate>low && candidate<high) next=candidate;
        }
        if (next==t) break;
        t=next;
      }
      float s=1.0-t;
      float value=s*s*s*start.y+3.0*s*s*t*(start.y+startHandles.w)+
          3.0*s*t*t*(end.y+endHandles.y)+t*t*t*end.y;
      return clamp(value*0.5+0.5,0.0,1.0);
    }
  )";
}

bool bind_noise_remap(SkRuntimeShaderBuilder& builder,
                      const std::vector<core::SplineProfilePoint>& points) {
  builder.uniform("remapCount")=static_cast<float>(points.size());
  if(points.empty()) {
    builder.child("remapData")=SkShaders::Color(SK_ColorBLACK); return true;
  }
  if(points.size()<2U || points.size()>64U) return false;
  auto& cache=noise_remap_cache();
  for(const auto& entry:cache.entries) if(entry.shader && entry.values==points) {
    builder.child("remapData")=entry.shader; return true;
  }
  std::vector<std::array<float,4>> data(points.size()*2U);
  for(std::size_t i=0;i<points.size();++i) {
    const auto& point=points[i];
    data[i]={float(point.position),float(point.value),0,1};
    data[points.size()+i]={float(point.in_handle.x),float(point.in_handle.y),
        float(point.out_handle.x),float(point.out_handle.y)};
  }
  auto shader=parameter_texture_shader(data,static_cast<int>(points.size()),2);
  if(!shader) return false;
  cache.entries[cache.next++%cache.entries.size()]={points,shader};
  builder.child("remapData")=std::move(shader);
  return true;
}
