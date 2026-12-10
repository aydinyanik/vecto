const char* temporal_pose_source() {
  return R"(
    uniform shader motionData;
    uniform float4 minimumX; uniform float4 extentX;
    uniform float4 minimumY; uniform float4 extentY;
    uniform int count; uniform float2 origin; uniform float rasterScale;
    struct TimeInterval {int low;int high;float weight;float duration;};
    float motionTime(int i) {return lastTime*unpackTime(motionData.eval(float2(float(i)+0.5,8.5)));}
    float4 motionX(int i) {
      float p=float(i)+0.5;
      return minimumX+extentX*float4(unpackTime(motionData.eval(float2(p,0.5))),
          unpackTime(motionData.eval(float2(p,1.5))),unpackTime(motionData.eval(float2(p,2.5))),
          unpackTime(motionData.eval(float2(p,3.5))));
    }
    float4 motionY(int i) {
      float p=float(i)+0.5;
      return minimumY+extentY*float4(unpackTime(motionData.eval(float2(p,4.5))),
          unpackTime(motionData.eval(float2(p,5.5))),unpackTime(motionData.eval(float2(p,6.5))),
          unpackTime(motionData.eval(float2(p,7.5))));
    }
    TimeInterval temporalInterval(float time) {
      TimeInterval interval;interval.low=0;interval.high=count-1;
      float lowTime=0;float highTime=lastTime;
      for(int i=0;i<9;++i) if(interval.low+1<interval.high) {
        int middle=(interval.low+interval.high)/2;float middleTime=motionTime(middle);
        if(time<middleTime) {interval.high=middle;highTime=middleTime;}
        else {interval.low=middle;lowTime=middleTime;}
      }
      if(time>=highTime) {interval.low=interval.high;lowTime=highTime;}
      float duration=highTime-lowTime;
      interval.duration=duration;
      interval.weight=duration>0 ? clamp((time-lowTime)/duration,0,1) : 0;
      return interval;
    }
    float4 temporalPoseX(TimeInterval interval) {
      float4 value=motionX(interval.low);
      return interval.low==interval.high?value:mix(value,motionX(interval.high),interval.weight);
    }
    float4 temporalPoseY(TimeInterval interval) {
      float4 value=motionY(interval.low);
      return interval.low==interval.high?value:mix(value,motionY(interval.high),interval.weight);
    }
  )";
}
struct TemporalPoseData {
  sk_sp<SkShader> grid;
  std::array<float,4> minimum_x{},extent_x{},minimum_y{},extent_y{};
  std::array<float,4> minimum_bounds{},extent_bounds{};
};
TemporalPoseData temporal_pose_data(const core::EvaluatedEffect& effect) {
  TemporalPoseData result;
  if (effect.temporal_motion.empty() || effect.temporal_motion.size()>core::temporal_transform_capacity) return result;
  const auto components=[](const auto& pose) {
    const auto& m=pose.to_owner;const auto& b=pose.geometry_bounds;
    return std::array{m.a,m.c,m.tx,pose.geometry_size.x,m.b,m.d,m.ty,pose.geometry_size.y,b.x,b.y,b.width,b.height};
  };
  auto minimum=components(effect.temporal_motion.front()),maximum=minimum;
  for (const auto& pose:effect.temporal_motion) {
    const auto values=components(pose);
    for (std::size_t i=0;i<values.size();++i) {minimum[i]=std::min(minimum[i],values[i]);maximum[i]=std::max(maximum[i],values[i]);}
  }
  const double first=effect.temporal_motion.front().frame,duration=effect.temporal_motion.back().frame-first;
  const auto count=effect.temporal_motion.size();std::vector<float> data(count*13);
  for (std::size_t i=0;i<count;++i) {
    const auto& pose=effect.temporal_motion[i];const auto values=components(pose);
    for (std::size_t row=0;row<values.size();++row)
      data[(row<8?row:row+1)*count+i]=maximum[row]>minimum[row]?float((values[row]-minimum[row])/(maximum[row]-minimum[row])):0;
    data[8*count+i]=duration>0?float((pose.frame-first)/duration):0;
  }
  result.grid=temporal_data_shader(data,int(count),13);
  for (std::size_t i=0;i<4;++i) {
    result.minimum_x[i]=float(minimum[i]);result.extent_x[i]=float(maximum[i]-minimum[i]);
    result.minimum_y[i]=float(minimum[i+4]);result.extent_y[i]=float(maximum[i+4]-minimum[i+4]);
    result.minimum_bounds[i]=float(minimum[i+8]);result.extent_bounds[i]=float(maximum[i+8]-minimum[i+8]);
  }
  return result;
}
template<class Set>
void temporal_pose_uniforms(Set set,const core::EvaluatedEffect& effect,const TemporalPoseData& pose,core::Rect bounds,double scale) {
  set("minimumX",pose.minimum_x);set("extentX",pose.extent_x);set("minimumY",pose.minimum_y);set("extentY",pose.extent_y);
  set("count",int(effect.temporal_motion.size()));set("origin",std::array{float(bounds.x),float(bounds.y)});set("rasterScale",float(scale));
}
