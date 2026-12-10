const char* temporal_time_source() {
  return R"(
    uniform shader offsetGrid;
    uniform float2 offsetScale; uniform float2 offsetTranslate;
    uniform float offsetMinimum; uniform float offsetExtent;
    uniform float currentTime; uniform float rangeStart; uniform float rangeEnd;
    uniform float frameDuration; uniform float firstTime; uniform float lastTime;
    uniform int boundary; uniform int snapFrames;
    float unpackTime(half4 pixel) {
      float3 bytes=floor(float3(pixel.rgb)*255.0+0.5);
      return dot(bytes,float3(65536.0,256.0,1.0))/16777215.0;
    }
    float3 offsetSample(float2 p) {
      if(offsetExtent==0) return float3(offsetMinimum,0,0);
      float2 q=p*offsetScale+offsetTranslate-0.5;
      float2 b=floor(q)+0.5; float2 f=fract(q);
      float a=unpackTime(offsetGrid.eval(b)),c=unpackTime(offsetGrid.eval(b+float2(1,0)));
      float d=unpackTime(offsetGrid.eval(b+float2(0,1))),e=unpackTime(offsetGrid.eval(b+float2(1,1)));
      float top=mix(a,c,f.x),bottom=mix(d,e,f.x);
      return float3(offsetMinimum+offsetExtent*mix(top,bottom,f.y),
          offsetExtent*mix(c-a,e-d,f.y)*offsetScale.x,offsetExtent*(bottom-top)*offsetScale.y);
    }
    float4 temporalSample(float2 p) {
      float3 sampled=offsetSample(p);
      // Without crossfade the offset is a whole number of frames: the source
      // stays one frame instead of a time between two rendered frames.
      if(snapFrames!=0) sampled=float3(floor(sampled.x/frameDuration+0.5)*frameDuration,0,0);
      float t=currentTime+sampled.x;float2 gradient=sampled.yz;
      if(t<rangeStart || t>rangeEnd) {
        if(boundary==3) return float4(0);
        float span=rangeEnd-rangeStart;
        if(boundary==0 || span<=0) {t=clamp(t,rangeStart,rangeEnd);gradient=float2(0);}
        else {
          float period=boundary==2 ? 2*span : span+frameDuration;
          float phase=t-rangeStart; phase-=floor(phase/period)*period;
          if(boundary==2 && phase>span) gradient=-gradient;
          if(boundary==1 && phase>span) gradient=float2(0);
          t=min(rangeEnd,rangeStart+(boundary==2 && phase>span ? period-phase : phase));
        }
      }
      if(t<firstTime || t>lastTime) gradient=float2(0);
      return float4(clamp(t,firstTime,lastTime),1,gradient);
    }
    float2 temporalTime(float2 p) {return temporalSample(p).xy;}
  )";
}
template<class Set>
void temporal_time_uniforms(Set set,const core::EvaluatedEffect& effect,
    const TemporalParameter& offset,double first,double last) {
  const auto seconds=[&](double frame) {return float((frame-first)/effect.temporal_fps);};
  // Authored offsets are frames or seconds; the shader works in seconds.
  const auto& settings=effect.temporal_shift;
  const float unit=settings.units==core::TemporalShiftUnits::frames ? float(1/effect.temporal_fps) : 1.f;
  set("offsetScale",offset.scale);set("offsetTranslate",offset.translate);
  set("offsetMinimum",offset.minimum*unit);set("offsetExtent",offset.extent*unit);
  set("snapFrames",int(!settings.crossfade));
  set("currentTime",seconds(effect.temporal_frame));set("frameDuration",float(1/effect.temporal_fps));
  set("rangeStart",seconds(effect.temporal_start));set("rangeEnd",seconds(effect.temporal_end));
  set("firstTime",0.f);set("lastTime",seconds(last));set("boundary",int(effect.temporal_shift.boundary));
}
void bind_temporal_time(SkRuntimeEffectBuilder& builder,const core::EvaluatedEffect& effect,
    const TemporalParameter& offset,double first,double last) {
  builder.child("offsetGrid")=offset.grid;
  temporal_time_uniforms([&](const char* name,const auto& value) {
    if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(value)>>) builder.uniform(name)=value;
    else builder.uniform(name).set(value.data(),int(value.size()));
  },effect,offset,first,last);
}
