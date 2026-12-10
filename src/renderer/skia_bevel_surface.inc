// Shared relief math for the direct (hard) and filtered (smooth/soft) normals.
constexpr const char* kBevelSurfaceShader=R"(
  uniform shader mask; uniform shader seeds; uniform shader profiles;
  uniform shader widthMap; uniform shader depthMap; uniform shader outerWidthMap; uniform shader outerDepthMap;
  uniform shader textureAmount; uniform shader noise;
  uniform float gridScale; uniform float miterLimit; uniform float profileRange; uniform float profileSteps;
  uniform int mode; uniform int profile; uniform int outerProfile; uniform int corner;
  uniform int preserveFace; uniform int separateOuter; uniform int recessed;
  uniform int textureEnabled;
  const float PI=3.14159265359;
  float2 seedAt(float2 p) {
    float4 seed=seeds.eval(p*gridScale);
    return (seed.rg*512+float2(seed.b,(seed.a-.5)*2))*8/gridScale;
  }
  float2 closestSeed(float2 p) {
    float2 seed=seedAt(p);float nearest=dot(p-seed,p-seed);
    // Flood labels belong to coarse texel centers, not the actual query.
    for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
      float2 candidate=seedAt(p+float2(x,y)/gridScale);
      float distance2=dot(p-candidate,p-candidate);
      if(distance2<nearest) {seed=candidate;nearest=distance2;}
    }
    return seed;
  }
  float alpha(float2 p) {return float(mask.eval(p).a);}
  float2 inward(float2 p) {
    float e=1/gridScale;
    float2 g=float2(alpha(p+float2(e,0))-alpha(p-float2(e,0)),
                    alpha(p+float2(0,e))-alpha(p-float2(0,e)));
    return length(g)>.00001 ? normalize(g) : float2(0,1);
  }
  float2 fitBoundaryLine(float2 a,float2 b,out float2 origin,out float residual,int count) {
    // Average the raster uncertainty over the incident run. Using just its two
    // endpoint seeds makes a small angular error grow along a long miter.
    // Static loop bounds retain runtime-effect ES2 compatibility for both counts.
    float2 points[25];origin=float2(0);
    for(int i=0;i<25;++i) if(i<count) {points[i]=seedAt(mix(a,b,float(i)/float(count-1)));origin+=points[i];}
    origin/=float(count);float xx=0,xy=0,yy=0;
    for(int i=0;i<25;++i) if(i<count) {float2 d=points[i]-origin;xx+=d.x*d.x;xy+=d.x*d.y;yy+=d.y*d.y;}
    float eigenvalue=(xx+yy+sqrt((xx-yy)*(xx-yy)+4*xy*xy))*.5;
    float2 direction=xx>=yy ? float2(eigenvalue-yy,xy) : float2(xy,eigenvalue-xx);
    direction=length(direction)<.0001 ? normalize(b-a) : normalize(direction);
    float2 n=float2(-direction.y,direction.x);
    if(count==25) for(int pass=0;pass<2;++pass) {
      // A few samples entering a rounded cap must not tilt an otherwise planar
      // run. Retain the unweighted residual below to reject genuinely curved runs.
      float weights[25];float total=0;float2 center=float2(0);
      for(int i=0;i<25;++i) {
        float r=dot(points[i]-origin,n)*gridScale*4;
        weights[i]=1/(1+r*r);total+=weights[i];center+=points[i]*weights[i];
      }
      origin=center/total;xx=0;xy=0;yy=0;
      for(int i=0;i<25;++i) {
        float2 d=points[i]-origin;float w=weights[i];xx+=w*d.x*d.x;xy+=w*d.x*d.y;yy+=w*d.y*d.y;
      }
      eigenvalue=(xx+yy+sqrt((xx-yy)*(xx-yy)+4*xy*xy))*.5;
      direction=xx>=yy ? float2(eigenvalue-yy,xy) : float2(xy,eigenvalue-xx);
      direction=length(direction)<.0001 ? normalize(b-a) : normalize(direction);
      n=float2(-direction.y,direction.x);
    }
    residual=0;
    for(int i=0;i<25;++i) if(i<count) {float d=dot(points[i]-origin,n);residual+=d*d;}
    residual=sqrt(residual/float(count));return dot(direction,b-a)<0 ? -direction : direction;
  }
  bool stabilizeBoundaryLine(float2 a,float2 b,inout float2 origin,inout float2 normal) {
    // A short raster fit can still rotate slightly from seed to seed. The
    // silhouette's one-sided profile exposes that noise even on a flat face.
    // Average a longer, denser run only when it verifies the same straight edge;
    // crossing a rounded cap or another contour must retain the local geometry.
    float2 fitted;float residual;
    float2 line=fitBoundaryLine(2*a-b,2*b-a,fitted,residual,25);
    float2 n=float2(-line.y,line.x);if(dot(n,normal)<0) n=-n;
    float support=max(abs(dot(a-fitted,n)),abs(dot(b-fitted,n)));
    if(residual>.25/gridScale || support>.75/gridScale || dot(n,normal)<=.995) return false;
    origin=fitted;normal=n;return true;
  }
  // Return signed distance and its geometric gradient together. Differencing
  // independently selected jump-flood sites turns subpixel seed changes into
  // false lighting normals, especially when the bounded grid is downsampled.
  float3 reconstructedBoundary(float2 p,out float2 edge,out float2 normal,out bool cornerMetric) {
    cornerMetric=false;
    float2 seed=seedAt(p);edge=seed;normal=inward(seed);
    float2 delta=p-edge;float distance=length(delta);
    bool inside=alpha(p)>.00001 && (dot(delta,normal)>=0 || distance>1.5/gridScale);
    float sign=inside ? 1 : -1;
    float3 result=float3(sign*distance,distance>.0001 ? sign*delta/distance : normal);
    // Partial alpha is coverage, not a reliable side test at a subpixel edge.
    // Keep the geometric inward orientation even if the seed-side estimate
    // disagrees there; flipping the normal creates a specular antialias fringe.
    if(dot(result.yz,normal)<0) result.yz=-result.yz;
    float span=6/gridScale;
    float2 tangent=float2(-normal.y,normal.x);
    // Classify a straight run at the contour, before distant flood-label probes
    // can turn its raster-normal noise into alternating line/curve branches.
    float2 localA=seedAt(edge+tangent*span*2),localB=seedAt(edge-tangent*span*2);
    if(length(localA-localB)>span*2) {
      // Shorten the centered fit near a rounded end, requiring a tighter
      // residual so the smaller footprint does not flatten genuine curvature.
      for(int window=0;window<2;++window) {
        float2 middle=(localA+localB)*.5,halfRun=(localA-localB)*(window==0 ? 1.5 : .5);
        float2 origin;float residual;
        float2 line=fitBoundaryLine(middle+halfRun,middle-halfRun,origin,residual,25);
        float2 n=float2(-line.y,line.x);if(dot(n,normal)<0) n=-n;
        float d=dot(p-origin,n);float2 q=p-n*d,offset=n*(2/gridScale);
        // A single antialias seed may be an outlier. Validate the fitted contour
        // beyond the bilinear coverage fringe, rather than vetoing a flat run.
        bool supported=residual<(window==0 ? .35 : .25)/gridScale && length(q-edge)<span*6;
        for(int i=-1;i<=1;++i) {
          float2 check=q+line*(float(i)*4/gridScale);
          float inner=alpha(check+offset);
          if(inner<=.00001 || alpha(check-offset)>.00001) supported=false;
        }
        if(supported) {edge=q;normal=n;return float3(d,n);}
      }
    }
    // Probe on the uncovered side. An inward probe can cross a narrow corner's
    // wedge and choose its opposite face, turning a straight side into a curve.
    float2 probe=inside ? edge : p;
    float2 a=seedAt(probe+(-normal+tangent)*span);
    float2 b=seedAt(probe+(-normal-tangent)*span);
    // Across a concave medial seam, neighboring queries can select distant
    // contour sections. They are competing surfaces, not one curve to fit.
    if(!inside && distance>2*span && max(length(a-edge),length(b-edge))>2*span) {
      edge=closestSeed(p);normal=inward(edge);tangent=float2(-normal.y,normal.x);
      float2 localA=seedAt(edge+tangent*span),localB=seedAt(edge-tangent*span);
      // Keep a verified local face planar without flattening a curved shoulder.
      if(length(localA-localB)>span) {
        float2 origin;float residual;float2 direction=fitBoundaryLine(localA,localB,origin,residual,9);
        float2 n=float2(-direction.y,direction.x);if(dot(n,normal)<0) n=-n;
        bool planar=dot(inward(localA),inward(localB))>.98;
        bool stable=stabilizeBoundaryLine(localA,localB,origin,n);
        float d=dot(p-origin,n);float2 q=p-n*d,offset=n*(1.5/gridScale);
        // A distant nearest seed can be displaced along an otherwise straight
        // edge. Use the verified run's reach rather than reverting to its noisy
        // radial normal when the projected point is still supported by the mask.
        if((planar || stable) && residual<.25/gridScale && length(q-edge)<span*(stable ? 3 : 1) &&
            alpha(q+offset)>.00001 && alpha(q-offset)<=.00001) {
          edge=q;normal=n;return float3(d,n);
        }
      }
      delta=p-edge;distance=length(delta);
      return float3(-distance,-delta/max(distance,.0001));
    }
    float2 directionA=(a-edge)/max(length(a-edge),.0001),directionB=(b-edge)/max(length(b-edge),.0001);
    float2 advanceA=seedAt(a+directionA*span)-a,advanceB=seedAt(b+directionB*span)-b;
    if(min(length(a-edge),length(b-edge))<span*.2 || length(a-b)<span*.2 || dot(a-edge,b-edge)>0 ||
        dot(advanceA,directionA)<span*.2 || dot(advanceB,directionB)<span*.2) {
      // At an acute corner the raster normal can belong to either face. One
      // tangent probe then stops at the endpoint instead of finding the other
      // incident edge. Search the local boundary, discarding endpoint probes
      // that cannot continue along an edge, and retain the widest pair of arms.
      float2 candidates[8];float2 arms[8];bool usable[8];
      for(int i=0;i<8;++i) {
        float angle=float(i)*PI*.25;
        float2 q=seedAt(edge+floor(float2(cos(angle),sin(angle))+.5)*span);
        float size=length(q-edge);float2 arm=(q-edge)/max(size,.0001);
        float2 next=seedAt(q+arm*span);
        candidates[i]=q;arms[i]=arm;
        usable[i]=size>span*.2 && length(next-q)>span*.2 && dot(next-q,arm)>span*.2;
      }
      float widest=2;
      for(int i=0;i<8;++i) for(int j=0;j<8;++j) {
        if(j<=i || !usable[i] || !usable[j]) continue;
        float spread=dot(arms[i],arms[j]);
        if(spread<widest) {widest=spread;a=candidates[i];b=candidates[j];}
      }
    }
    if(min(length(a-edge),length(b-edge))<span*.2 || length(a-b)<span*.2) return result;
    // A chord supplies a stable tangent on a genuinely curved boundary. It is
    // not a corner: do not intersect successive tangents and invent tiny miters.
    float chordLength=length(b-a);float2 chord=(b-a)/chordLength, curveNormal=float2(-chord.y,chord.x);
    float2 sampleNormal=inward(a)+inward(b);
    if(dot(curveNormal,sampleNormal)<0) curveNormal=-curveNormal;
    normal=curveNormal;result.yz=normal;
    float middle=dot(seed-a,chord)/chordLength,sag=dot(seed-a,normal);
    if(middle>.1 && middle<.9 && abs(sag)<chordLength*.5) {
      // Project onto a local quadratic instead of holding a chord normal over
      // every nearest-site cell. The latter visibly quantizes curved lighting.
      float bend=sag/(middle*(1-middle));
      float t=clamp(dot(p-a,chord)/chordLength,0,1);
      for(int i=0;i<3;++i) {
        float2 q=a+chord*(chordLength*t)+curveNormal*(bend*t*(1-t));
        float2 dq=chord*chordLength+curveNormal*(bend*(1-2*t));
        float denominator=dot(dq,dq)-2*bend*dot(q-p,curveNormal);
        t=clamp(t-dot(q-p,dq)/max(denominator,.0001),0,1);
      }
      edge=a+chord*(chordLength*t)+curveNormal*(bend*t*(1-t));
      normal=normalize(curveNormal*chordLength-chord*(bend*(1-2*t)));
      float2 offset=p-edge;float size=length(offset);
      // A projection clamped to an arc endpoint is a point distance, not the
      // infinite tangent's signed half-plane (which can call empty pixels inside).
      float2 gradient=size>.0001 ? sign*offset/size : normal;
      if(dot(gradient,normal)<0) gradient=-gradient;
      result=float3(sign*size,gradient);
    }
    float2 aa=seedAt(a+normalize(a-seed)*span);
    float2 bb=seedAt(b+normalize(b-seed)*span);
    if(min(length(aa-a),length(bb-b))<span*.2) return result;
    float2 ta=normalize(aa-a), tb=normalize(bb-b);
    float2 na=float2(ta.y,-ta.x), nb=float2(tb.y,-tb.x);
    if(dot(na,inward(a))>0) na=-na;
    if(dot(nb,inward(b))>0) nb=-nb;
    float cosine=dot(na,nb), determinant=na.x*nb.y-na.y*nb.x;
    if(cosine>=.98) {
      float residual;float2 origin;float2 line=fitBoundaryLine(aa,bb,origin,residual,9);float2 n=float2(-line.y,line.x);
      if(dot(n,normal)<0) n=-n;
      residual=max(residual,max(abs(dot(seed-origin,n)),max(abs(dot(a-origin,n)),abs(dot(b-origin,n)))));
      if(residual<=.75/gridScale) {
        stabilizeBoundaryLine(aa,bb,origin,n);
        float d=dot(p-origin,n);edge=p-n*d;normal=n;
        return float3(d,n);
      }
      return result;
    }
    if(cosine<=-.9999 || abs(determinant)<.001) return result;
    // Require straight incident edges beyond the fit, not just two samples of
    // a curve. This distinguishes an authored corner from a rounded source.
    float2 aaa=seedAt(aa+ta*span*3), bbb=seedAt(bb+tb*span*3);
    if(min(length(aaa-aa),length(bbb-bb))<span*.2) return result;
    // Once straightness is established, use the full incident baseline rather
    // than a single short segment. A tiny angular error otherwise grows into a
    // visible coverage gap at the far end of a long, acute miter.
    float errorA,errorB;float2 fittedA,fittedB;
    ta=fitBoundaryLine(a,aaa,fittedA,errorA,9);tb=fitBoundaryLine(b,bbb,fittedB,errorB,9);
    float2 refinedA=float2(ta.y,-ta.x),refinedB=float2(tb.y,-tb.x);
    if(dot(refinedA,na)<0) refinedA=-refinedA;
    if(dot(refinedB,nb)<0) refinedB=-refinedB;
    // One near-vertex seed can contain both faces' antialias coverage. Judge
    // straightness by the whole run, rather than switching joins at that seed.
    if(max(errorA,errorB)>.5/gridScale) return result;
    na=refinedA;nb=refinedB;a=fittedA;b=fittedB;
    cosine=dot(na,nb);determinant=na.x*nb.y-na.y*nb.x;
    // A short probe near a shoulder can suggest a turn which the complete
    // straight runs disprove. Reclassify after refinement instead of using an
    // unstable intersection of nearly parallel lines as a curved fallback.
    if(cosine>=.98) {
      float residual;float2 origin;float2 line=fitBoundaryLine(aaa,bbb,origin,residual,9);
      float2 n=float2(-line.y,line.x);if(dot(n,na+nb)>0) n=-n;
      if(max(residual,abs(dot(seed-origin,n)))<=.75/gridScale) {
        stabilizeBoundaryLine(aaa,bbb,origin,n);
        float d=dot(p-origin,n);edge=p-n*d;normal=n;return float3(d,n);
      }
      return result;
    }
    if(cosine<=-.9999 || abs(determinant)<.001) return result;
    bool convex=dot(b-a,na)<0 && dot(a-b,nb)<0;
    float ca=dot(a,na), cb=dot(b,nb);
    float2 vertex=float2(ca*nb.y-na.y*cb,na.x*cb-ca*nb.x)/determinant;
    if(length(vertex-seed)>(convex ? 2*span : distance+2*span)) {
      // A remote intersection is not a local corner. A probe may have crossed
      // a shoulder while the actual nearest face is still straight. Prefer a
      // fitted face only if it agrees with the seed and the input straddles its
      // projected segment, rather than inventing curvature from that bad join.
      for(int i=0;i<2;++i) {
        float error=i==0 ? errorA : errorB;
        float2 origin=i==0 ? a : b,n=i==0 ? -na : -nb;
        if(error>.25/gridScale || abs(dot(seed-origin,n))>.25/gridScale) continue;
        float d=dot(p-origin,n);float2 projected=p-n*d;
        float2 tangent=float2(-n.y,n.x)*(4/gridScale),offset=n*(1.5/gridScale);
        bool supported=true;
        for(int j=-1;j<=1;++j) {
          float2 q=projected+tangent*float(j);
          if(alpha(q+offset)<=.00001 || alpha(q-offset)>.00001) supported=false;
        }
        if(supported) {edge=projected;normal=n;return float3(d,n);}
      }
      return result;
    }
    // Verify the actual wedge on the input, not the virtual intersection of
    // straight runs beyond a rounded source corner. A concave vertex instead
    // requires an empty outward wedge; its nearest incident face stays planar.
    float2 wedge=normalize(na+nb)*(1.5/gridScale);
    if(convex ? alpha(vertex-wedge)<=.00001 : alpha(vertex+wedge)>.00001) return result;
    // Long tangents on a shallow curve can look straight within raster error.
    // A real corner also has both incident faces close to their intersection.
    // Abrupt turns mix both faces' antialias footprints near the vertex.
    float cornerUncertainty=(.5+.125*(1-cosine))/gridScale;
    for(int i=1;i<=3;++i) {
      float reach=float(i)*2/gridScale;
      float error=max(abs(dot(closestSeed(vertex+ta*reach)-vertex,na)),
          abs(dot(closestSeed(vertex+tb*reach)-vertex,nb)));
      if(error>cornerUncertainty) return result;
    }
    cornerMetric=true;
    float2 v=p-vertex;
    if((convex && inside) || dot(v,ta)>0 || dot(v,tb)>0) {
      float alongA=dot(v,ta),alongB=dot(v,tb);
      float2 pa=vertex+ta*max(alongA,0),pb=vertex+tb*max(alongB,0);
      bool first=alongA>0 && (alongB<=0 || length(p-pa)<length(p-pb));
      edge=first ? pa : pb;normal=first ? -na : -nb;
      float3 plane=float3(dot(p-edge,normal),normal);
      // Close to an acute vertex, stepping along just one face normal can cross
      // the other edge. Sample color along the inward bisector while retaining
      // the selected face's distance and lighting gradient.
      if(length(edge-vertex)<2*span) normal=-normalize(na+nb);
      return plane;
    }
    // The true corner position and its inward bisector also provide a reliable
    // input-color sample. A noisy raster gradient can point outside an acute
    // corner and produce a transparent/white wedge across the whole cap.
    edge=vertex;normal=-normalize(na+nb);
    float radius=length(v);
    if(!convex) return float3(sign*radius,sign*v/max(radius,.0001));
    if(corner==2) return float3(-radius,-v/max(radius,.0001));
    float da=dot(v,na),db=dot(v,nb);float metric=max(da,db);
    float2 gradient=da>db ? na : nb;
    float limit=radius/miterLimit;
    float2 limitGradient=v/max(radius,.0001)/miterLimit;
    if(corner==1) {limit=dot(v,na+nb)/(1+cosine);limitGradient=(na+nb)/(1+cosine);}
    if(limit>metric) {metric=limit;gradient=limitGradient;}
    return float3(-metric,-gradient);
  }
  float3 boundaryAt(float2 p,out float2 edge,out float2 normal,bool coverageDistance,out float reliefDistance) {
    bool cornerMetric;float3 result=reconstructedBoundary(p,edge,normal,cornerMetric);
    reliefDistance=result.x;
    if(corner==2 || !cornerMetric) {
      float2 seed=closestSeed(p),delta=p-seed;float distance=length(delta);
      float2 sourceNormal=inward(seed);
      float sign=alpha(p)>.00001 && (dot(delta,sourceNormal)>=0 || distance>1.5/gridScale) ? 1 : -1;
      // Curves follow the actual boundary under every join style. Only a verified
      // sharp corner may use the extended miter/bevel metric. Fitted tangents
      // across curved shoulders must not invent a face or extend its endpoint.
      float2 probe=normal*(2/gridScale);
      bool supported=alpha(edge+probe)>.00001 && alpha(edge-probe)<=.00001;
      float error=abs(result.x-sign*distance);
      bool planarSupport=false;
      if(supported && error>.75/gridScale && length(result.yz-normal)<.0001) {
        planarSupport=true;float2 tangent=float2(-normal.y,normal.x)*(4/gridScale);
        for(int i=-1;i<=1;i+=2) {
          float2 q=edge+tangent*float(i);
          if(alpha(q+probe)<=.00001 || alpha(q-probe)>.00001) planarSupport=false;
        }
      }
      if(!supported || (error>.75/gridScale && !planarSupport)) {
        edge=seed;normal=sourceNormal;
        float2 gradient=distance>.0001 ? sign*delta/distance : normal;
        if(dot(gradient,normal)<0) gradient=-gradient;
        result=float3(sign*distance,gradient);
        reliefDistance=result.x;
      } else if(coverageDistance && error>.25/gridScale) {
        // Keep the continuous normal of a verified face, but bound its coverage
        // against the actual seed. This correction is only for coverage: mixing
        // seed and fitted distances in the relief introduces subpixel height
        // jumps that the filtered derivative turns into waves on a planar face.
        result.x=sign*distance;
      }
    }
    return result;
  }
  float signedDistance(float2 p) {
    float2 edge,normal;float reliefDistance;return boundaryAt(p,edge,normal,false,reliefDistance).x;
  }
  float effectiveWidth(float2 p,float distance) {
    float w=(distance<0 && separateOuter!=0 ? outerWidthMap.eval(p).r : widthMap.eval(p).r);
    if(preserveFace!=0 && distance>=0 && w>0) {
      float2 edge=seedAt(p), n=inward(edge), other=seedAt(edge+n*(w*2+1));
      if(dot(n,inward(other))<-.5) w=min(w,length(other-edge)*.45);
    }
    return max(w,0);
  }
  float profileValue(float t,bool outer) {
    t=clamp(t/profileRange,0,1);
    int kind=outer && separateOuter!=0 ? outerProfile : profile;
    float v=t;
    if(kind==0) v=sqrt(max(0,1-(1-t)*(1-t)));
    if(kind==2) v=1-sqrt(max(0,1-t*t));
    if(kind==3) v=1-abs(2*t-1);
    if(kind==4) v=floor(t*profileSteps)/profileSteps;
    if(kind==5) v=1-abs(mod(t*4,2)-1);
    if(kind==6) v=abs(2*t-1);
    if(kind==7) v=profiles.eval(float2(t*1023+.5,outer && separateOuter!=0 ? 1.5 : .5)).r;
    return v;
  }
  float heightAtDistance(float2 p,float d) {
    float w=effectiveWidth(p,d);
    if(w<=.0001) return 0;
    bool outer=d<0;
    float t=clamp(outer ? 1+d/w : d/w,0,1);
    float innerDepth=depthMap.eval(p).r;
    float depth=outer && separateOuter!=0 ? outerDepthMap.eval(p).r : innerDepth;
    // Anchor the unaffected face at zero, and join the actual profile endpoint
    // heights at the outline. Groove, inverted/custom curves and unequal outer
    // depths must not introduce an extra cliff there.
    float face=profileValue(1,false);
    float border=(profileValue(0,false)-face)*innerDepth;
    float h=(profileValue(t,false)-face)*innerDepth;
    if(outer) {
      if(mode==0 || mode==4) h=border;
      else {
        float relief=(profileValue(t,true)-profileValue(1,true))*depth;
        h=mode==1 ? relief : border+(mode==3 ? -relief : relief);
      }
    } else if(mode==1) h=0;
    bool activeSide=outer ? mode!=0 && mode!=4 : mode!=1;
    if(textureEnabled!=0 && activeSide && abs(d)<w) {
      float detail=float(noise.eval(p).r)*2-1;
      h+=depth*textureAmount.eval(p).r*detail*sin(PI*t);
    }
    return h*(recessed!=0 ? -1 : 1);
  }
  float heightAt(float2 p) {return heightAtDistance(p,signedDistance(p));}
)";

constexpr const char* kBevelHeightShader=R"(
  uniform float heightUnit;
  float4 main(float2 p) {
    if(seeds.eval(p).a<=0) return encodeHeight(0);
    float2 point=p/gridScale,edge,normal;float reliefDistance;float3 boundary=boundaryAt(point,edge,normal,false,reliefDistance);
    float h=heightAtDistance(point,boundary.x);
    int kind=boundary.x<0 && separateOuter!=0 ? outerProfile : profile;
    if(kind==4) {
      // Integrate a stepped profile over the texel before reducing the relief.
      // Reuse the local distance gradient instead of fitting 16 more boundaries.
      h=0;
      for(int y=0;y<4;++y) for(int x=0;x<4;++x) {
        float2 offset=(float2(x,y)-1.5)*(.25/gridScale);
        h+=heightAtDistance(point+offset,boundary.x+dot(boundary.yz,offset));
      }
      h/=16;
    }
    return encodeHeight(h/heightUnit);
  }
)";
