// State is an arrival-time front on the world-aligned simulation grid:
// history = (age seconds, travel t as a fraction of Reach, coverage, strength),
// pigment = undiluted premultiplied ink. Transparent (decal) state means "not
// reached"; reached cells keep strength above zero. Source pixels at least half
// covered are reservoirs: they hold the live source and emit afresh every step
// (age zero), so the front grows from stored ages only.
// Travel t is a shortest-distance field and strength is recomputed from it each
// step, so dilution stays smooth instead of accumulating along arrival paths.
// Paper texture changes local speed and reach, never the travelled distance.
// Feathering samples paper at each cell's estimated nearest edge point (back
// along the distance gradient), stretched along the ray: streaks stay coherent
// along the outward direction and distort both the dilution and the outer edge.
// Paper (r) and flow potential (g), decoded once per frame for every pass.
sk_sp<SkRuntimeEffect> ink_bleed_paper_runtime() {
  static const auto runtime=effect_field_runtime(R"(
    uniform shader paperNoise; uniform shader flowNoise;
    float decode(float n) {return n<=.04045 ? n/12.92 : pow((n+.055)/1.055,2.4);}
    half4 main(float2 p) {
      return half4(decode(float(paperNoise.eval(p).r)),decode(float(flowNoise.eval(p).r)),0,1);
    }
  )");
  return runtime;
}
sk_sp<SkRuntimeEffect> ink_bleed_runtime() {
  static const auto runtime=effect_field_runtime(R"(
    uniform shader sourceImage; uniform shader historyImage; uniform shader pigmentImage; uniform shader stateImage;
    uniform shader paperImage; uniform shader spread; uniform shader reach; uniform shader dilution;
    uniform float2 rasterOrigin; uniform float rasterScale; uniform float unitPixels;
    uniform float2 gravity; uniform float paperGrain; uniform float diffusion;
    uniform float feathering; uniform float density; uniform float decay;
    uniform float flowAmount; uniform float flowPixels;
    uniform float dt; uniform float initialize; uniform float outputPigment;
    const float kMaximumAge=8; const float kWetSeconds=1; const float kSettledAge=.5;
    float noiseAt(float2 p) {return float(paperImage.eval(p).r);}
    // Local travel bias: uniform Gravity plus the curl of the flow potential,
    // which is divergence-free and so swirls paths without piling them up.
    float2 bias(float2 p) {
      float2 v=gravity;
      if (flowAmount>0) {
        float h=2;
        float l=float(paperImage.eval(p-float2(h,0)).g), r=float(paperImage.eval(p+float2(h,0)).g);
        float u=float(paperImage.eval(p-float2(0,h)).g), d=float(paperImage.eval(p+float2(0,h)).g);
        float2 curl=float2(d-u,l-r)/(2*h)*flowPixels*1.5;
        float m=length(curl); if (m>1) curl/=m;
        v+=flowAmount*curl;
      }
      float m=length(v); return m>.85 ? v*(.85/m) : v;
    }
    // Reached axis neighbours give the outward distance gradient. Missing ones
    // lie beyond the front, so they count one step further out than `t` (or than
    // the nearest reached neighbour when this cell has no distance yet).
    float distanceAt(float2 p,inout float nearest) {
      float4 s=float4(historyImage.eval(p));
      if (s.w<=0 || s.x<0) return -1;
      nearest=min(nearest,s.y); return s.y;
    }
    float2 gradient(float2 p,float t,float step,out float nearest) {
      nearest=1e4;
      float right=distanceAt(p+float2(1,0),nearest), left=distanceAt(p-float2(1,0),nearest);
      float down=distanceAt(p+float2(0,1),nearest), up=distanceAt(p-float2(0,1),nearest);
      float beyond=(t>=0 ? t : nearest)+step;
      right=right<0 ? beyond : right; left=left<0 ? beyond : left;
      down=down<0 ? beyond : down; up=up<0 ? beyond : up;
      return float2(right-left,down-up)*.5;
    }
    float streak(float2 p,float t,float reachPx,float2 g) {
      float m=length(g); if (m<1e-6 || feathering<=0) return .5;
      return smoothstep(.15,.85,noiseAt(p-g/m*(t*reachPx*.75)));
    }
    float strength(float2 world,float t,float streakValue) {
      float x=clamp(t*(1+feathering*(2*streakValue-1)),0,1);
      // Negative exponential falloff, normalized to reach 1 at Reach; Decay 0 is linear.
      float k=max(decay,0), falloff=k<1e-3 ? x : (1-exp(-k*x))/(1-exp(-k));
      return max(density*(1-clamp(float(dilution.eval(world).r),0,1)*falloff),.001);
    }
    // Whether any search neighbour has ink. Most of the window has none: those
    // cells skip the search's Field, paper and gradient reads.
    bool reachable(float2 p) {
      for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x) {
        if ((x==0 || x*x==4) && (y==0 || y*y==4)) continue;
        float4 s=float4(historyImage.eval(p+float2(x,y)));
        if (s.w>0 && s.x>=0) return true;
      }
      return false;
    }
    // Both passes run this with identical inputs, so they agree on every choice.
    bool search(float2 p,float2 world,float4 own,out float bestAge,out float bestT,out float speed,out float2 origin) {
      float spreadPx=max(float(spread.eval(world).r),0)*unitPixels;
      float reachPx=max(float(reach.eval(world).r),0)*unitPixels;
      float n=smoothstep(.2,.8,noiseAt(p));
      bool valid=own.w>0;
      float nearest; float2 g=gradient(p,valid ? own.y : -1,1/max(reachPx,1e-3),nearest);
      float estimate=valid ? own.y : nearest+1/max(reachPx,1e-3);
      float feather=nearest<1e3 || valid ? streak(p,estimate,reachPx,g) : .5;
      float paper=mix(1,.1+1.8*n,paperGrain);
      float limit=max(mix(1,.55+.9*n,paperGrain)*(1+.8*feathering*(2*feather-1)),.05);
      bestAge=valid ? own.x : -1e4; bestT=valid ? own.y : 1e4; origin=float2(0);
      speed=valid ? spreadPx*paper*sqrt(max(0,1-own.y/limit)) : 0;
      if (spreadPx<=0 || reachPx<=0) return valid;
      float2 flow=bias(p);
      // 16 neighbours (king plus knight moves) keep uniform fronts near-circular.
      for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x) {
        if ((x==0 || x*x==4) && (y==0 || y*y==4)) continue;
        float2 o=float2(x,y); float4 s=float4(historyImage.eval(p+o));
        if (s.w<=0 || s.x<0) continue;
        float len=length(o), slope=dot(-o/len,flow);
        float t=s.y+len*(1-slope)/reachPx;
        if (t>=limit) continue;
        float v=spreadPx*paper*(1+slope)*sqrt(1-t/limit);
        if (v<=1e-4) continue;
        float age=s.x-len/v;
        if (age>bestAge) {bestAge=age; speed=v;}
        if (t<bestT) {bestT=t; origin=o;}
      }
      return bestAge>-1e3;
    }
    half4 main(float2 p) {
      float4 source=float4(sourceImage.eval(p));
      if (source.a>=.5) {
        if (outputPigment<.5) return half4(0,0,1,1);
        // Emit body color, not antialiased edge alpha: otherwise each radial
        // chain inherits a different edge coverage and the stain streaks, and an
        // acute corner tints its whole Voronoi wedge. 5x5 reaches the body of
        // acute tips; only antialiased edge pixels pay for it.
        float body=source.a;
        if (body<.999) for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x)
          body=max(body,float(sourceImage.eval(p+float2(x,y)).a));
        return half4(source*(body/source.a));
      }
      if (initialize>.5) return half4(0);
      float2 world=(p+rasterOrigin)/rasterScale;
      float4 own=float4(historyImage.eval(p));
      // Settled ink skips the arrival search and keeps its pigment, but its
      // distance still relaxes through its 8 neighbours: a shorter path that
      // arrives late must not leave a flat seam where two fronts met.
      bool settled=own.w>0 && own.x>kSettledAge;
      if (outputPigment<.5) {
        if (settled) {
          float reachPx=max(float(reach.eval(world).r),0)*unitPixels, t=own.y;
          float2 flow=bias(p);
          if (reachPx>0) for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
            if (x==0 && y==0) continue;
            float2 o=float2(x,y); float4 s=float4(historyImage.eval(p+o));
            if (s.w<=0 || s.x<0) continue;
            float len=length(o);
            t=min(t,s.y+len*(1-dot(-o/len,flow))/reachPx);
          }
          float nearest; float2 g=gradient(p,t,1/max(reachPx,1e-3),nearest);
          return half4(min(own.x+dt,kMaximumAge),t,own.z,strength(world,t,streak(p,t,reachPx,g)));
        }
        if (own.w<=0 && !reachable(p)) return half4(0);
        float age,t,speed; float2 origin;
        if (!search(p,world,own,age,t,speed,origin)) return half4(0);
        age=min(age+dt,kMaximumAge);
        // Coverage is antialiasing only: reached cells are opaque, and the cell
        // ahead of the front ramps in by its sub-pixel distance to arrival.
        float reachPx=max(float(reach.eval(world).r),0)*unitPixels, nearest;
        float2 g=gradient(p,t,1/max(reachPx,1e-3),nearest);
        return half4(age,t,max(own.w>0 ? own.z : 0,clamp(1+age*speed,0,1)),strength(world,t,streak(p,t,reachPx,g)));
      }
      float4 next=float4(stateImage.eval(p));
      if (next.w<=0) return half4(0);
      float4 pigment=float4(pigmentImage.eval(p));
      if (!settled) {
        float age,t,speed; float2 origin;
        if (search(p,world,own,age,t,speed,origin) && (origin.x!=0 || origin.y!=0)) pigment=float4(pigmentImage.eval(p+origin));
      }
      if (next.x>0 && next.x<kWetSeconds && diffusion>0) {
        // Wet ink mixes with reached neighbours, then settles as it dries.
        float4 sum=float4(0); float weight=0;
        for (int i=0;i<4;++i) {
          float2 o=i==0 ? float2(1,0) : i==1 ? float2(-1,0) : i==2 ? float2(0,1) : float2(0,-1);
          float4 s=float4(historyImage.eval(p+o));
          if (s.w<=0 || s.x<0) continue;
          sum+=float4(pigmentImage.eval(p+o))*s.z; weight+=s.z;
        }
        if (weight>0) pigment=mix(pigment,sum/weight,diffusion*min(1,dt*8)*(1-next.x/kWetSeconds));
      }
      return half4(pigment);
    }
  )");
  return runtime;
}
sk_sp<SkRuntimeEffect> ink_bleed_output_runtime() {
  static const auto runtime=effect_field_runtime(R"(
    uniform shader currentImage; uniform shader historyImage; uniform shader pigmentImage; uniform shader sourceImage;
    uniform float4 basis; uniform float2 translate; uniform float inexactInput;
    uniform float edgeDarkening; uniform float edgeWidth; uniform float blendWidth; uniform float reachPixels; uniform float hueShift;
    float coverage(float2 raster) {return clamp(float(historyImage.eval(raster).z),0,1);}
    half4 main(float2 p) {
      float2 raster=float2(dot(p,basis.xy),dot(p,basis.zw))+translate;
      float4 base=inexactInput>.5 ? float4(sourceImage.eval(raster)) : float4(currentImage.eval(p));
      float4 state=float4(historyImage.eval(raster));
      float cover=clamp(state.z,0,1);
      float strength=clamp(state.w,0,1);
      float4 pigment=float4(pigmentImage.eval(raster));
      if (blendWidth>0 && state.w>0 && reachPixels>0) {
        // Where fronts from different origins meet, the distance field has a
        // ridge: both sides lie closer to their own source. Measure how far the
        // centre rises above opposite samples, then mix strength and color
        // across the ridge so crossing ink merges instead of leaving a seam.
        float ridge=0;
        for (int i=0;i<4;++i) {
          float a=float(i)*.785398163; float2 d=float2(cos(a),sin(a))*blendWidth;
          float4 x=float4(historyImage.eval(raster+d)), y=float4(historyImage.eval(raster-d));
          if (x.w>0 && y.w>0) ridge=max(ridge,state.y-.5*(x.y+y.y));
        }
        float seam=smoothstep(0,1,clamp(ridge*reachPixels/blendWidth,0,1));
        if (seam>.001) {
          float4 color=pigment; float sum=strength, weight=1;
          for (int i=0;i<8;++i) {
            float a=float(i)*.785398163; float2 d=float2(cos(a),sin(a))*blendWidth*.6;
            float4 x=float4(historyImage.eval(raster+d));
            if (x.w<=0) continue;
            color+=float4(pigmentImage.eval(raster+d)); sum+=clamp(x.w,0,1); weight+=1;
          }
          pigment=mix(pigment,color/weight,seam); strength=mix(strength,sum/weight,seam);
        }
      }
      float4 ink=pigment*cover*strength;
      if (ink.a<=1e-5) return half4(base);
      float k=0;
      if (edgeDarkening>0) {
        // Pigment pools at the front, like the dark rim of a dried ink stain.
        // Uncovered ring samples measure closeness to the edge within Edge Width.
        float outside=0;
        for (int i=0;i<8;++i) {
          float a=float(i)*.785398163;
          float2 d=float2(cos(a),sin(a))*edgeWidth;
          outside+=2-coverage(raster+d)-coverage(raster+d*.5);
        }
        k=edgeDarkening*cover*smoothstep(0,1,clamp(outside/8,0,1));
      }
      float alpha=min(1,ink.a*(1+1.5*k));
      float3 rgb=ink.rgb/ink.a;
      // Travelled ink rotates hue about the gray axis, reaching Hue Shift at Reach.
      float hue=radians(hueShift*clamp(state.y,0,1));
      if (hue!=0) {
        const float3 axis=float3(.57735027);
        rgb=max(rgb*cos(hue)+cross(axis,rgb)*sin(hue)+axis*dot(axis,rgb)*(1-cos(hue)),0);
      }
      ink=float4(rgb*(1-.7*k)*alpha,alpha);
      return half4(base+ink*(1-base.a));
    }
  )");
  return runtime;
}
