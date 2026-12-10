// Shared time-sampled coverage for fills and strokes. Paint remains a child of
// the normal material renderer; object, normalized and world coordinates differ.
const char* temporal_curve_source() {
  return R"(
    uniform shader curveData;
    uniform float curveCount; uniform float dataWidth;
    uniform float2 curveMinimum; uniform float2 curveExtent;
    uniform shader curveList; uniform shader materialPaint;
    uniform float listWidth; uniform float radius; uniform int evenOdd;
    uniform int paintSpace; uniform float opacity; uniform float4 paintBounds;
    uniform float4 minimumBounds; uniform float4 extentBounds;
    float4 geometryBounds(int i) {
      float p=float(i)+0.5;
      return minimumBounds+extentBounds*float4(unpackTime(motionData.eval(float2(p,9.5))),
          unpackTime(motionData.eval(float2(p,10.5))),unpackTime(motionData.eval(float2(p,11.5))),
          unpackTime(motionData.eval(float2(p,12.5))));
    }
    float listedCurve(float index) {
      float row=floor(index/listWidth);
      return floor(2048*unpackTime(curveList.eval(float2(index-row*listWidth+0.5,row+0.5)))+0.5);
    }
    float curveScalar(float index) {
      float row=floor(index/dataWidth);
      return unpackTime(curveData.eval(float2(index-row*dataWidth+0.5,row+0.5)));
    }
    float2 curvePoint(int frame,float curve,float point) {
      float index=(float(frame)*curveCount+curve)*8+point*2;
      return curveMinimum+curveExtent*float2(curveScalar(index),curveScalar(index+1));
    }
    struct CubicCurve {float2 p0;float2 p1;float2 p2;float2 p3;};
    CubicCurve curveAt(int frame,float curve) {
      CubicCurve value;value.p0=curvePoint(frame,curve,0);value.p1=curvePoint(frame,curve,1);
      value.p2=curvePoint(frame,curve,2);value.p3=curvePoint(frame,curve,3);return value;
    }
    float2 curveValue(CubicCurve curve,float u) {
      float2 a=mix(curve.p0,curve.p1,u),b=mix(curve.p1,curve.p2,u),c=mix(curve.p2,curve.p3,u);
      return mix(mix(a,b,u),mix(b,c,u),u);
    }
    float4 cubicDistance(float2 q,float2 p0,float2 p1,float2 p2,float2 p3) {
      float2 a=-p0+3*p1-3*p2+p3,b=3*p0-6*p1+3*p2,c=3*(p1-p0),d=p0-q;
      float best=dot(d,d),closest=0;float2 nearest=d;
      if(dot(p3-q,p3-q)<best) {best=dot(p3-q,p3-q);closest=1;nearest=p3-q;}
      float2 chord=p3-p0;
      float projected=clamp(dot(q-p0,chord)/max(dot(chord,chord),1e-20),0,1);
      for(int seed=0;seed<2;++seed) {
        float u=seed==0?projected:0.5;
        for(int iteration=0;iteration<6;++iteration) {
          float2 v=((a*u+b)*u+c)*u+d;
          float2 first=(3*a*u+2*b)*u+c,second=6*a*u+2*b;
          if(dot(v,v)<best) {best=dot(v,v);closest=u;nearest=v;}
          float denominator=dot(first,first)+dot(v,second);
          if(abs(denominator)<1e-12) break;
          u=clamp(u-dot(v,first)/denominator,0,1);
        }
        float2 v=((a*u+b)*u+c)*u+d;
        if(dot(v,v)<best) {best=dot(v,v);closest=u;nearest=v;}
      }
      float distance=sqrt(max(best,0));return float4(distance,closest,-nearest/max(distance,1e-10));
    }
    CubicCurve mixCurve(CubicCurve a,CubicCurve b,float weight) {
      CubicCurve c;c.p0=mix(a.p0,b.p0,weight);c.p1=mix(a.p1,b.p1,weight);
      c.p2=mix(a.p2,b.p2,weight);c.p3=mix(a.p3,b.p3,weight);return c;
    }
    float2 posedPoint(float2 p,float4 x,float4 y) {
      return float2(dot(x.xy,p)+x.z,dot(y.xy,p)+y.z);
    }
    CubicCurve posedCurve(CubicCurve c,float4 x,float4 y) {
      c.p0=posedPoint(c.p0,x,y);c.p1=posedPoint(c.p1,x,y);
      c.p2=posedPoint(c.p2,x,y);c.p3=posedPoint(c.p3,x,y);return c;
    }
    int curveWinding(CubicCurve c,float2 q) {
      float2 low=min(min(c.p0,c.p1),min(c.p2,c.p3)),high=max(max(c.p0,c.p1),max(c.p2,c.p3));
      if(q.y<low.y || q.y>=high.y || q.x>=high.x) return 0;
      // Split at y extrema before ray crossing. Half-open intervals count a
      // shared endpoint once, for both even-odd and nonzero contour semantics.
      float a=3*(-c.p0.y+3*c.p1.y-3*c.p2.y+c.p3.y);
      float b=6*(c.p0.y-2*c.p1.y+c.p2.y),d=3*(c.p1.y-c.p0.y);
      float t1=1,t2=1;
      if(abs(a)<1e-7) {if(abs(b)>1e-7) t1=clamp(-d/b,0,1);}
      else if(b*b-4*a*d>0) {
        float root=sqrt(b*b-4*a*d);
        float r1=(-b-root)/(2*a),r2=(-b+root)/(2*a);
        t1=clamp(min(r1,r2),0,1);t2=clamp(max(r1,r2),0,1);
      }
      float start=0;int winding=0;
      for(int part=0;part<3;++part) {
        float end=part==0?t1:part==1?t2:1;
        float y0=curveValue(c,start).y,y1=curveValue(c,end).y;
        if(end>start && ((y0<=q.y && q.y<y1) || (y1<=q.y && q.y<y0))) {
          float lo=start,hi=end;
          for(int iteration=0;iteration<12;++iteration) {
            float middle=(lo+hi)*0.5,value=curveValue(c,middle).y;
            if((value<q.y)==(y0<y1)) lo=middle;else hi=middle;
          }
          if(curveValue(c,(lo+hi)*0.5).x>q.x) winding+=y1>y0?1:-1;
        }
        start=end;
      }
      return winding;
    }
    bool filled(int winding) {return evenOdd!=0?mod(float(winding),2.0)!=0.0:winding!=0;}
    float4 temporalCoverage(float2 p,float2 range) {
      float4 time=temporalSample(p);if(time.y==0) return float4(0);
      TimeInterval interval=temporalInterval(time.x);
      float4 x0=motionX(interval.low),y0=motionY(interval.low),x1=x0,y1=y0;
      if(interval.low!=interval.high) {x1=motionX(interval.high);y1=motionY(interval.high);}
      float4 x=mix(x0,x1,interval.weight),y=mix(y0,y1,interval.weight);
      if(x.w<=0 || y.w<=0) return float4(0);
      float determinant=x.x*y.y-x.y*y.x;
      if(abs(determinant)<1e-12) return float4(0);
      float2 ownerPoint=p/rasterScale+origin;
      float2 q=ownerPoint-float2(x.z,y.z);
      q=float2(y.y*q.x-x.y*q.y,x.x*q.y-y.x*q.x)/determinant;
      float coverage=0,edge=1e20;float2 probe=q;int winding=0;
      float2 padding=max(radius,0)*float2(abs(x.x)+abs(x.y),abs(y.x)+abs(y.y))+2/rasterScale;
      for(int j=0;j<2048;++j) {
        if(float(j)>=range.y) break;
        float curve=listedCurve(range.x+float(j));
        CubicCurve a=curveAt(interval.low,curve),b=a;
        if(interval.low!=interval.high) b=curveAt(interval.high,curve);
        CubicCurve c=mixCurve(a,b,interval.weight),posed=posedCurve(c,x,y);
        if(radius<0) winding+=curveWinding(posed,ownerPoint);
        float2 low=min(min(posed.p0,posed.p1),min(posed.p2,posed.p3))-padding;
        float2 high=max(max(posed.p0,posed.p1),max(posed.p2,posed.p3))+padding;
        if(ownerPoint.x<low.x || ownerPoint.y<low.y || ownerPoint.x>high.x || ownerPoint.y>high.y) continue;
        float4 closest=cubicDistance(q,c.p0,c.p1,c.p2,c.p3);
        float2 normal=closest.zw;
        float2 gradient=float2(normal.x*y.y-normal.y*y.x,-normal.x*x.y+normal.y*x.x)/(determinant*rasterScale);
        if(interval.duration>0) {
          float3 vx=(x1.xyz-x0.xyz)/interval.duration,vy=(y1.xyz-y0.xyz)/interval.duration;
          float2 moved=float2(dot(vx.xy,q)+vx.z,dot(vy.xy,q)+vy.z);
          float2 velocity=-float2(y.y*moved.x-x.y*moved.y,x.x*moved.y-y.x*moved.x)/determinant;
          velocity-=(curveValue(b,closest.y)-curveValue(a,closest.y))/interval.duration;
          gradient+=dot(normal,velocity)*time.zw;
        }
        float footprint=max(abs(gradient.x)+abs(gradient.y),1e-5);
        if(radius>=0) coverage=max(coverage,clamp(0.5+(radius-closest.x)/footprint,0,1)-clamp(0.5+(-radius-closest.x)/footprint,0,1));
        else if(closest.x/footprint<edge) {
          edge=closest.x/footprint;probe=q-normal*(closest.x+1e-4);
        }
      }
      if(radius<0) {
        bool inside=filled(winding);
        coverage=clamp(0.5+(inside?edge:-edge),0,1);
        // Nonzero overlaps have internal contour edges, which must stay opaque.
        if(evenOdd==0 && edge<0.5) {
          int other=0;float2 test=posedPoint(probe,x,y);
          for(int j=0;j<2048;++j) {
            if(float(j)>=range.y) break;
            float curve=listedCurve(range.x+float(j));CubicCurve a=curveAt(interval.low,curve),b=a;
            if(interval.low!=interval.high) b=curveAt(interval.high,curve);
            other+=curveWinding(posedCurve(mixCurve(a,b,interval.weight),x,y),test);
          }
          if(filled(other)==inside) coverage=inside?1:0;
        }
      }
      if(coverage<=0) return float4(0);
      float2 paintPoint=paintSpace==2?ownerPoint:q;
      if(paintSpace==1) {
        float4 bounds=mix(geometryBounds(interval.low),geometryBounds(interval.high),interval.weight);
        paintPoint=paintBounds.xy+(q-bounds.xy)/max(bounds.zw,float2(1e-10))*paintBounds.zw;
      }
      return float4(materialPaint.eval(paintPoint))*(coverage*opacity);
    }
  )";
}
