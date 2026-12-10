// Explicit support is tested before lighting. Flat input is never ambient-lit.
constexpr const char* kBevelShader=R"(
  uniform shader image;
  uniform blender highlightBlend; uniform blender shadowBlend; uniform blender secondBlend;
  uniform float soften;
  uniform float gloss; uniform float highlightOpacity; uniform float shadowOpacity; uniform float shadowStrength;
  uniform float secondIntensity;
  uniform float4 highlightColor; uniform float4 shadowColor; uniform float4 secondColor;
  uniform float3 light; uniform float3 secondLight;
  uniform int technique; uniform int glossProfile; uniform int secondEnabled;
  float2 profileGradient(float2 p,float d,float w,float2 distanceGradient) {
    float e=min(.5/gridScale,w*.125);
    float target=(d<0 ? -1 : 1)*clamp(abs(d),2*e,w-2*e);
    // Shade the real profile up to its boundary, then antialias its color.
    // Differencing across the clamped exterior invents a flattening normal.
    // Linearize only distance; fields and texture keep their actual samples.
    return float2(heightAtDistance(p+float2(e,0),target+distanceGradient.x*e)-
                  heightAtDistance(p-float2(e,0),target-distanceGradient.x*e),
                  heightAtDistance(p+float2(0,e),target+distanceGradient.y*e)-
                  heightAtDistance(p-float2(0,e),target-distanceGradient.y*e))/(2*e);
  }
  float2 surfaceGradient(float2 p,float d,float w,float2 distanceGradient) {
    if(technique==1 && soften<=0) return profileGradient(p,d,w,distanceGradient);
    float sampleStep=max(.5/gridScale,soften*.5);
    if(technique==0) sampleStep=max(sampleStep,w*profileRange/8);
    // Preserve a firmer face join than Smooth while filtering the curved relief.
    if(technique==2) sampleStep=max(sampleStep,w*profileRange/18);
    float2 gradient=filteredHeightGradient(p,sampleStep);
    if(d<0 && w+d<3*sampleStep) {
      // Outside coverage there is no flat surface to mix into the relief.
      // Restore its one-sided profile normal over the exterior filter footprint.
      float rim=clamp((w+d-sampleStep)/(2*sampleStep),0,1);
      rim=rim*rim*rim*(10+rim*(6*rim-15));
      gradient=mix(profileGradient(p,d,w,distanceGradient),gradient,rim);
    }
    // Meet the original flat artwork tangentially, but retain the real normal
    // at an exterior silhouette: there is no flat face beyond that silhouette.
    float join=1;
    if(d>=0) join=clamp((w-d)/(2*sampleStep),0,1);
    if(mode==1) join=clamp(-d/(2*sampleStep),0,1);
    // Match curvature as well as slope at the ends of the normal transition.
    // A cubic ramp leaves a narrow change in curvature visible in glossy relief.
    float fade=join*join*join*(10+join*(6*join-15));
    return gradient*fade;
  }
  float2 illumination(float3 n,float3 l) {
    float diffuse=dot(n,l)-l.z;
    float3 halfVector=normalize(l+float3(0,0,1));
    float specular=pow(max(dot(n,halfVector),0),gloss)-pow(max(halfVector.z,0),gloss);
    float hi=clamp(max(diffuse,0)+max(specular,0),0,1);
    float lo=clamp(-diffuse,0,1);
    if(glossProfile!=0) {
      // Remap strength, preserving the flat-normal zero exactly.
      if(hi>0) hi=profiles.eval(float2(hi*1023+.5,2.5)).r;
      if(lo>0) lo=profiles.eval(float2(lo*1023+.5,2.5)).r;
    }
    return float2(hi,lo);
  }
  half4 edgeSample(float2 edge,float2 normal) {
    float step=max(1.5,1.5/gridScale);
    half4 result=image.eval(edge+normal*step);
    for(int i=2;i<=4;i+=2) {
      half4 candidate=image.eval(edge+normal*(step*float(i)));
      if(candidate.a>result.a) result=candidate;
    }
    if(result.a<1) for(int i=0;i<16;++i) {
      float angle=float(i)*PI*.125;
      half4 candidate=image.eval(edge+float2(cos(angle),sin(angle))*step*4);
      if(candidate.a>result.a) result=candidate;
    }
    return result;
  }
  half4 main(float2 p) {
    half4 original=image.eval(p);
    if(seeds.eval(p*gridScale).a<=0) return original;
    float2 edge,normal;float reliefDistance;float3 boundary=boundaryAt(p,edge,normal,true,reliefDistance);
    float d=boundary.x, w=effectiveWidth(p,d);
    if(w<=.0001) return original;
    bool outer=d<0;
    float depth=outer && separateOuter!=0 ? outerDepthMap.eval(p).r : depthMap.eval(p).r;
    if(depth<=.0001) return original;
    if((mode==0 || mode==4) && outer) return original;
    float support=clamp((w-abs(d))*gridScale+.5,0,1);
    if(support<=0) return original;
    if(mode==4 && alpha(p)<=.00001) return original;
    half4 edgeColor=edgeSample(edge,normal);
    // Covered antialias samples can straddle both the mask footprint and the
    // bounded distance grid. Do not leave those source-edge pixels unfilled.
    float fringeWidth=(original.a>0 ? 3.0 : 1.5)/gridScale;
    bool fringe=mode!=0 && mode!=4 && abs(d)<fringeWidth && original.a<edgeColor.a;
    if(fringe && separateOuter!=0)
      fringe=outerWidthMap.eval(p).r>.0001 && outerDepthMap.eval(p).r>.0001;
    if(mode==1 && !outer && !fringe) return original;
    float2 gradient=surfaceGradient(p,reliefDistance,w,boundary.yz);
    if(!outer && !fringe && dot(gradient,gradient)==0) return original;
    float3 n=normalize(float3(-gradient,1));
    // Exterior bands extend the nearby input's coverage; they never invent an
    // opaque rectangle. Interior bands retain even fractional input alpha.
    float coverage=original.a;
    if((outer || fringe) && mode!=4) coverage=max(coverage,float(edgeColor.a));
    if(coverage<=0) return original;
    half4 base=original.a>0 ? half4(original.rgb/original.a,1)
        : half4(edgeColor.rgb/max(edgeColor.a,half(.00001)),1);
    float2 intensity=illumination(n,light);
    float h=intensity.x*highlightOpacity*highlightColor.a;
    float s=clamp(intensity.y*shadowStrength,0,1)*shadowOpacity*shadowColor.a;
    base=shadowBlend.eval(half4(shadowColor.rgb*s,s),base);
    base=highlightBlend.eval(half4(highlightColor.rgb*h,h),base);
    if(secondEnabled!=0) {
      float strength=illumination(n,secondLight).x*secondIntensity*secondColor.a;
      base=secondBlend.eval(half4(secondColor.rgb*strength,strength),base);
    }
    half4 result=half4(base.rgb*coverage,coverage);
    // Fill the *uncovered* fraction under the original antialias fringe. An
    // exterior bevel must not leave a translucent seam, nor relight the artwork
    // already covering that pixel. Preserve authored opacity rather than SrcOver
    // stacking two translucent copies of the same object. Zero-alpha light
    // stays added over any band, as normal compositing would.
    if(mode==1 || original.a<=0)
      result=half4(original.rgb+base.rgb*(coverage-original.a),coverage);
    return mix(original,result,half(support));
  }
)";
