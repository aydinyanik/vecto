sk_sp<SkRuntimeEffect> organic_flow_runtime() {
  static const auto runtime=effect_field_runtime((std::string(kLightAlphaSksl)+kImageChannelMath+R"(
    uniform shader sourceImage; uniform shader historyImage; uniform shader noiseImage;
    uniform shader sourceRemap; uniform shader growth; uniform shader flow;
    uniform shader influence; uniform shader restoreAmount;
    uniform float2 rasterOrigin; uniform float rasterScale; uniform float historyScale;
    uniform float4 ownerToWorld; uniform float4 worldToOwner;
    uniform float2 stepX; uniform float2 stepY;
    uniform float patternScale; uniform float dt; uniform float restoreElapsed;
    uniform float initialize; uniform int sourceChannel; uniform float sourceInvert;
    float encode(float c) {return c<=.0031308 ? c*12.92 : 1.055*pow(max(c,0),1.0/2.4)-.055;}
    float noiseAt(float2 p) {
      float n=float(noiseImage.eval(p).r);
      return n<=.04045 ? n/12.92 : pow((n+.055)/1.055,2.4);
    }
    float driver(float2 p) {
      float4 c=float4(sourceImage.eval(p));
      float3 rgb=clamp(lightStraight(c,1e-8),0,1);
      float value=imageChannel(encode(rgb.r),encode(rgb.g),encode(rgb.b),c.a,sourceChannel);
      // Hue is an angle. A periodic response keeps reds on either side of zero
      // adjacent, including through source inversion and arbitrary curve remaps.
      if (sourceChannel==4) value=.5+.5*cos(value*6.28318530718);
      if (sourceInvert>.5) value=1-value;
      return float(sourceRemap.eval(float2(.5+clamp(value,0,1)*511,.5)).r);
    }
    float2 seedAt(float2 p,float source) {
      float b=.08+.42*smoothstep(.25,.75,mix(noiseAt(p),source,.35));
      return float2(1-b*.5,b);
    }
    float4 stateAt(float2 p,float source) {
      float4 s=float4(historyImage.eval(p));
      s.xy/=historyScale;
      return s.z+s.w<.001 ? float4(0,0,seedAt(p,source)) : s;
    }
    half4 main(float2 p) {
      float2 world=(p+rasterOrigin)/rasterScale;
      float weight=clamp(float(influence.eval(world).r),0,1);
      float source=mix(.5,driver(p),weight);
      float2 seed=seedAt(p,source);
      if (initialize>.5) return half4(0,0,seed);
      float restoring=clamp(float(restoreAmount.eval(world).r),0,1);
      // Exact reset also clears the dependent chemical state, not just the map.
      if (restoring>=1) return half4(0,0,seed);
      float g=clamp(float(growth.eval(world).r),0,2);
      float limit=max(float(flow.eval(world).r),0);
      float2 nx=stepX,ny=stepY;
      float2 chemical=stateAt(p,source).zw;
      float4 x0=stateAt(p-nx,source),x1=stateAt(p+nx,source);
      float4 y0=stateAt(p-ny,source),y1=stateAt(p+ny,source);
      float2 curl=float2(y1.w-y0.w,x0.w-x1.w)*3.0;
      curl+=float2(noiseAt(p+ny)-noiseAt(p-ny),noiseAt(p-nx)-noiseAt(p+nx))*.75;
      float2 velocity=curl*patternScale*min(1,limit/max(patternScale,1));
      float2 worldVelocity=float2(dot(velocity,ownerToWorld.xy),dot(velocity,ownerToWorld.zw));
      float2 back=p-worldVelocity*dt*rasterScale;
      float4 carried=stateAt(back,source);
      float2 lap=x0.zw+x1.zw+y0.zw+y1.zw-4*chemical;
      float reaction=chemical.x*chemical.y*chemical.y*g;
      float feed=.025+.018*g+.010*source,kill=.054+.010*(1-source);
      chemical=clamp(carried.zw+dt*(float2(.16,.08)*lap+
          float2(-reaction+feed*(1-chemical.x),reaction-(kill+feed)*chemical.y)),0,1);
      float2 displacement=carried.xy-worldVelocity*dt;
      float2 local=float2(dot(displacement,worldToOwner.xy),dot(displacement,worldToOwner.zw));
      local=clamp(local,float2(-limit),float2(limit));
      displacement=float2(dot(local,ownerToWorld.xy),dot(local,ownerToWorld.zw));
      float keep=pow(1-restoring,restoreElapsed);
      return half4(displacement*(keep*rasterScale),mix(seed,chemical,keep));
    }
  )").c_str());
  return runtime;
}
sk_sp<SkRuntimeEffect> organic_flow_output_runtime() {
  static const auto runtime=effect_field_runtime(R"(
    uniform shader currentImage; uniform shader historyImage; uniform shader sourceImage;
    uniform float4 basis; uniform float2 translate; uniform float inexactInput;
    uniform float4 displacementBasis; uniform float historyScale;
    half4 main(float2 p) {
      float2 raster=float2(dot(p,basis.xy),dot(p,basis.zw))+translate;
      float2 displacement=float2(historyImage.eval(raster).rg)/historyScale;
      if (inexactInput>.5) return sourceImage.eval(raster+displacement*historyScale);
      float2 offset=float2(dot(displacement,displacementBasis.xy),dot(displacement,displacementBasis.zw));
      return currentImage.eval(p+offset);
    }
  )");
  return runtime;
}
