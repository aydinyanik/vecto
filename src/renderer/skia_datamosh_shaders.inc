sk_sp<SkRuntimeEffect> datamosh_motion_runtime() {
  static const auto runtime=effect_field_runtime((std::string(kLightAlphaSksl)+R"(
    uniform shader currentImage; uniform shader previousImage; uniform shader parentMotion;
    uniform float block; uniform float range; uniform float parentBlock; uniform float refine;
    uniform float2 cellOrigin; uniform float2 parentOrigin; uniform float2 rasterOrigin;
    float difference(float2 p,float2 motion) {
      float4 a=float4(currentImage.eval(p)),b=float4(previousImage.eval(p-motion));
      float3 d=lightStraight(a,.001)-lightStraight(b,.001);
      float coverage=(a.a>.001?1:0)-(b.a>.001?1:0);
      return dot(d,d)+4*coverage*coverage+.25*abs(a.a-b.a);
    }
    float cost(float2 p,float2 motion) {
      float total=0;
      for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x)
        total+=difference(p+float2(x,y)*block*.3,motion);
      return total;
    }
    // F16 storage and filtering make equal costs differ by about a part per thousand;
    // a uniform color change raises every cost alike. Only a clear improvement moves a
    // block, so ties keep the current motion instead of following rounding noise.
    bool better(float error,float best) {return error<best*.99-.00001;}
    half4 main(float2 p) {
      float2 center=(floor(p)+cellOrigin+.5)*block-rasterOrigin;
      float best=cost(center,float2(0)); float2 motion=float2(0);
      if (refine>.5) {
        // Subdivided blocks start from their parent's match instead of a wide search.
        float2 parent=floor((center+rasterOrigin)/parentBlock)-parentOrigin+.5;
        float2 start=(float2(parentMotion.eval(parent).rg)-.5)*range;
        float error=cost(center,start);
        if (better(error,best)) {best=error;motion=start;}
      } else {
        // Match actual source motion, then refine below block resolution. Equal
        // costs retain zero motion on static/flat regions; no synthetic movement.
        for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x) {
          float2 candidate=float2(x,y)*block*.5;
          float error=cost(center,candidate);
          if (better(error,best)) {best=error;motion=candidate;}
        }
      }
      float spacing=block*.25;
      for (int level=0;level<5;++level) {
        float2 base=motion;
        for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
          float2 candidate=base+float2(x,y)*spacing;
          float error=cost(center,candidate);
          if (better(error,best)) {best=error;motion=candidate;}
        }
        spacing*=.5;
      }
      // Detail selects Mixed Blocks subdivision: residual match error or source texture.
      float mean=0,square=0;
      for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        float4 c=float4(currentImage.eval(center+float2(x,y)*block*.3));
        float luma=dot(lightStraight(c,.001),float3(.2126,.7152,.0722));
        mean+=luma; square+=luma*luma;
      }
      mean/=9;
      float detail=clamp(2*sqrt(max(best/9,max(square/9-mean*mean,0))),0,1);
      return half4(half2(motion/range+.5),half(detail),1);
    }
  )").c_str());
  return runtime;
}

sk_sp<SkRuntimeEffect> datamosh_feedback_runtime() {
  static const auto runtime=effect_field_runtime((std::string(kLightAlphaSksl)+R"(
    uniform shader currentImage; uniform shader historyImage;
    uniform shader motionImage; uniform shader fineMotion;
    uniform shader motionStrength; uniform shader persistence;
    uniform shader refreshAmount; uniform shader corruption;
    uniform shader gravitySpeed; uniform shader gravityDirection; uniform shader channelSplit;
    uniform shader hueShift; uniform shader saturationDecay; uniform shader quantization;
    uniform float block; uniform float range; uniform float rasterScale;
    uniform float elapsed; uniform float seconds; uniform float seed;
    uniform float mixed; uniform float variation;
    uniform float2 cellOrigin; uniform float2 fineOrigin; uniform float2 rasterOrigin;
    float randomBlock(float2 cell) {
      float3 p=fract(float3(cell.x,cell.y,cell.x)*.1031+seed*.00013);
      p+=dot(p,p.yzx+33.33); return fract((p.x+p.y)*p.z);
    }
    // Float intermediates avoid half-precision reciprocal overflow on faint
    // antialiased/blurred coverage. Zero-alpha light moshes at its own weight.
    float weight(half4 value) {return lightWeight(float4(value));}
    float3 straight(half4 value) {return lightStraight(float4(value));}
    half4 main(float2 p) {
      float2 world=(p+rasterOrigin)/rasterScale;
      float2 cell=floor((p+rasterOrigin)/block);
      half4 coarse=motionImage.eval(cell-cellOrigin+.5);
      float2 motion=(float2(coarse.rg)-.5)*range; float size=block; float2 key=cell;
      if (float(coarse.b)>1-mixed) {
        // Mixed Blocks: detailed or poorly matched blocks split into four.
        size=block*.5; float2 fine=floor((p+rasterOrigin)/size); key=fine+.5;
        motion=(float2(fineMotion.eval(fine-fineOrigin+.5).rg)-.5)*range;
      }
      // Gravity drifts retained color every step; each block falls at its own speed.
      float angle=radians(float(gravityDirection.eval(world).r));
      float fall=max(float(gravitySpeed.eval(world).r),0)*rasterScale*seconds*
          max(0,1+variation*(2*randomBlock(key+float2(37,17))-1));
      float2 shift=motion*float(motionStrength.eval(world).r)+float2(cos(angle),sin(angle))*fall;
      half4 fresh=currentImage.eval(p);
      half4 history=historyImage.eval(p-shift);
      float amount=clamp(float(corruption.eval(world).r),0,1);
      float keep=pow(clamp(float(persistence.eval(world).r),0,1),elapsed)*
          pow(1-clamp(float(refreshAmount.eval(world).r),0,1),elapsed);
      // Missing color residuals accumulate in seeded blocks. Fresh pixels
      // initialize newly covered areas. Alpha is NEVER transported or faded.
      if (randomBlock(key)>=amount || weight(history)<=0 || weight(fresh)<=0 || history==fresh) return fresh;
      float3 rgb=straight(history);
      float split=clamp(float(channelSplit.eval(world).r),0,1);
      if (split>0) {
        half4 red=historyImage.eval(p-shift*(1+split)),blue=historyImage.eval(p-shift*(1-split));
        if (weight(red)>0) rgb.r=straight(red).r;
        if (weight(blue)>0) rgb.b=straight(blue).b;
      }
      // Trail looks converge with age: each step moves retained color further.
      float crunch=clamp(float(quantization.eval(world).r),0,1);
      if (crunch>0) {
        float pixel=max(2,size*.25);
        half4 blockColor=historyImage.eval((floor((p+rasterOrigin)/pixel)+.5)*pixel-rasterOrigin-shift);
        float levels=mix(32,3,crunch);
        float3 target=floor(max(weight(blockColor)>0 ? straight(blockColor) : rgb,0)*levels+.5)/levels;
        rgb=mix(rgb,target,1-pow(1-crunch,4*seconds));
      }
      float fade=clamp(float(saturationDecay.eval(world).r),0,1);
      if (fade>0) rgb=mix(float3(dot(rgb,float3(.2126,.7152,.0722))),rgb,pow(1-fade,seconds));
      float hue=radians(float(hueShift.eval(world).r)*seconds);
      if (hue!=0) {
        const float3 axis=float3(.57735027);
        rgb=max(rgb*cos(hue)+cross(axis,rgb)*sin(hue)+axis*dot(axis,rgb)*(1-cos(hue)),0);
      }
      rgb=mix(straight(fresh),rgb,keep);
      return half4(half3(rgb*weight(fresh)),fresh.a);
    }
  )").c_str());
  return runtime;
}

sk_sp<SkRuntimeEffect> datamosh_output_runtime() {
  static const auto runtime=effect_field_runtime((std::string(kLightAlphaSksl)+R"(
    uniform shader currentImage; uniform shader historyImage; uniform shader sourceImage;
    uniform float4 basis; uniform float2 translate; uniform float inexactInput;
    float weight(half4 value) {return lightWeight(float4(value));}
    float3 straight(half4 value) {return lightStraight(float4(value));}
    half4 main(float2 p) {
      half4 fresh=currentImage.eval(p);
      float2 worldRaster=float2(dot(p,basis.xy),dot(p,basis.zw))+translate;
      half4 history=historyImage.eval(worldRaster),source=sourceImage.eval(worldRaster);
      // A held video preview is another frame: its color plus this frame's residual
      // is no frame at all. Show the replay's exact moshed color, keeping coverage.
      if (inexactInput>0.5 && weight(history)>0 && weight(fresh)>0)
        return half4(half3(straight(history)*weight(fresh)),fresh.a);
      if (weight(history)<=0 || weight(source)<=0 || weight(fresh)<=0 || history==source) return fresh;
      // Transfer only the corrupted color residual. The native replay raster
      // and the current owner's raster can have different antialiasing phases.
      float3 delta=straight(history)-straight(source);
      return half4(half3(float3(fresh.rgb)+delta*weight(fresh)),fresh.a);
    }
  )").c_str());
  return runtime;
}
