// Marching squares locates the actual centerlines. Stroke width is measured in
// raster pixels from those segments, independently of the source's gradient.
constexpr const char* kContourGeometry=R"(
  uniform shader image; uniform shader lookup;
  uniform int source; uniform int count; uniform int start;
  uniform int distribution; uniform int wrapOffset;
  uniform float2 extent;
  float remapSource(float value) {
    float x=clamp(value,0,1)*1023,cell=floor(x);
    float a=contourScalar(float4(lookup.eval(float2(cell+.5,.5))));
    float b=contourScalar(float4(lookup.eval(float2(min(cell+1,1023)+.5,.5))));
    return mix(a,b,fract(x));
  }
  float4 valuesAt(float2 p) {
    float4 rgba=float4(image.eval(p));
    float3 rgb=clamp(rgba.a>0?rgba.rgb/rgba.a:float3(0),0,1);
    float v=rgba.a;
    if(source==0) v=dot(rgb,float3(.2126,.7152,.0722));
    else if(source==1 || source==2) {
      float3 hsl=extract_hsl(float3(encode(rgb.r),encode(rgb.g),encode(rgb.b)));
      v=source==1?hsl.x:hsl.y;
    } else if(source==3) v=rgb.r;
    else if(source==4) v=rgb.g;
    else if(source==5) v=rgb.b;
    v=remapSource(v);
    return float4(v,distribution==1?contourField(p,0,spacingTransform,spacingRange):1/float(count),
        contourField(p,1,offsetTransform,offsetRange),rgba.a);
  }
  void cellValues(float2 cell,out float4 a,out float4 b,out float4 c,out float4 d) {
    a=valuesAt(cell);b=valuesAt(cell+float2(1,0));
    c=valuesAt(cell+float2(1));d=valuesAt(cell+float2(0,1));
    if(source!=6) {
      // Coverage boundaries are not color-channel isolines.
      float weight=float(a.a>0)+float(b.a>0)+float(c.a>0)+float(d.a>0);
      float fallback=(a.r*float(a.a>0)+b.r*float(b.a>0)+c.r*float(c.a>0)+d.r*float(d.a>0))/max(weight,1);
      if(a.a<=0) a.r=fallback;if(b.a<=0) b.r=fallback;
      if(c.a<=0) c.r=fallback;if(d.a<=0) d.r=fallback;
    }
  }
  float4 segment(float2 p,float2 a,float2 b) {
    float2 edge=b-a;float squared=dot(edge,edge);
    float2 q=a+edge*clamp(dot(p-a,edge)/max(squared,1e-20),0,1);
    return float4(q,float2(-edge.y,edge.x)/sqrt(max(squared,1e-20)));
  }
  float squaredDistance(float2 p,float4 q) {float2 v=q.xy-p;return dot(v,v);}
  float4 closer(float2 p,float4 a,float4 b) {return squaredDistance(p,a)<=squaredDistance(p,b)?a:b;}
  float4 centerline(float2 p,float2 cell,int index,float4 a,float4 b,float4 c,float4 d) {
    float factor=float(index),anchor=0;
    if(start==0) {anchor=.5;factor-=.5*float(count-1);}
    else if(start==1) {anchor=1;factor=-factor;}
    if(distribution==0 && start!=0) factor+=start==1?-.5:.5;
    float4 f=float4(a.r,b.r,c.r,d.r)-anchor-factor*float4(a.g,b.g,c.g,d.g)-float4(a.b,b.b,c.b,d.b);
    // Work in unwrapped value space: a wrapping field must not introduce a
    // spurious contour where its threshold jumps between 1 and 0.
    if(wrapOffset!=0) f-=floor(dot(f,float4(.25))+.5);
    bool top=(f.x>0)!=(f.y>0),right=(f.y>0)!=(f.z>0);
    bool bottom=(f.z>0)!=(f.w>0),left=(f.w>0)!=(f.x>0);
    if(!top && !right && !bottom && !left) return float4(1e10,1e10,0,0);
    float2 h0=cell+float2(top?f.x/(f.x-f.y):0,0);
    float2 h1=cell+float2(1,right?f.y/(f.y-f.z):0);
    float2 h2=cell+float2(bottom?1-f.z/(f.z-f.w):0,1);
    float2 h3=cell+float2(0,left?1-f.w/(f.w-f.x):0);
    if(top && right && bottom && left) {
      // Asymptotic decider keeps saddle cells connected consistently.
      float determinant=f.x*f.z-f.y*f.w;
      if(abs(determinant)<1e-12) return closer(p,segment(p,h0,h2),segment(p,h1,h3));
      if(determinant>0) return closer(p,segment(p,h0,h1),segment(p,h2,h3));
      return closer(p,segment(p,h0,h3),segment(p,h1,h2));
    }
    if(top) return segment(p,h0,right?h1:(bottom?h2:h3));
    if(right) return segment(p,h1,bottom?h2:h3);
    return segment(p,h2,h3);
  }
  // Lossless cell/line identities through F16: each low coordinate has 11
  // bits; the two 5-bit high coordinates share one channel. The host admits
  // at most 65536 pixels per axis. Subpixel centerlines are recomputed.
  float4 packCell(float2 cell,int index) {
    float2 high=floor(cell/2048),low=cell-high*2048;
    return float4(low/2048,(high.x+32*high.y)/1024,float(index+1)/256);
  }
  float2 unpackCell(float4 seed) {
    float high=seed.b*1024;
    return seed.rg*2048+float2(mod(high,32),floor(high/32))*2048+.5;
  }
  float4 nearest(float4 seed,float2 p) {
    if(seed.a<=0) return float4(1e10,1e10,0,0);
    float2 cell=unpackCell(seed);float4 a,b,c,d;cellValues(cell,a,b,c,d);
    return centerline(p,cell,int(seed.a*256)-1,a,b,c,d);
  }
  // Exact box-filtered coverage of a straight stroke at any orientation.
  // Using its geometric normal avoids diagonal-dependent edge softness.
  float boxCoverage(float t,float2 normal) {
    float2 n=abs(normal);float radius=.5*(n.x+n.y);
    if(t<=-radius) return 0;if(t>=radius) return 1;
    if(min(n.x,n.y)<.001) return clamp(t/max(n.x,n.y)+.5,0,1);
    float4 v=max(float4(t+radius,t+.5*(n.x-n.y),t+.5*(n.y-n.x),t-radius),0);
    return clamp(dot(v*v,float4(1,-1,-1,1))/(2*n.x*n.y),0,1);
  }
)";
