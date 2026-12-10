// Card particles (particles-3d.md 8.3): a flat square in the particle's local XY plane,
// turned by its orientation (quaternion.glsl).
#include "quaternion.glsl"
// Screen half axes, in target pixels, of a Card with half edge `radius` pixels: its local X
// and Y turned by `q`, mapped through the projection's Jacobian at `point` (rows `r0`, `r1`
// and `r2` give clip x, y and w; `pixels` is the target size) and divided by the Jacobian's
// largest stretch. A Card facing the view keeps the Size convention (no depth scaling)
// and no half axis exceeds `radius`, so its bound is 2 * radius.
mat2 cardAxes(vec4 q,vec4 r0,vec4 r1,vec4 r2,vec4 point,vec2 pixels,float radius) {
  float w=dot(r2,point);vec2 ndc=vec2(dot(r0,point),dot(r1,point))/w;
  vec3 jx=.5*pixels.x*(r0.xyz-ndc.x*r2.xyz)/w,jy=.5*pixels.y*(r1.xyz-ndc.y*r2.xyz)/w;
  float a=dot(jx,jx),b=dot(jx,jy),c=dot(jy,jy),trace=a+c,det=a*c-b*b;
  float stretch=sqrt(max(.5*(trace+sqrt(max(trace*trace-4*det,0))),1e-30));
  vec3 u=quatRotate(q,vec3(1,0,0)),v=quatRotate(q,vec3(0,1,0));
  return mat2(vec2(dot(jx,u),dot(jy,u)),vec2(dot(jx,v),dot(jy,v)))*(radius/stretch);
}
// Pixels from the centre to the farthest corner, plus the pixel filter's reach.
float cardSupport(mat2 axes) {return max(length(axes[0]+axes[1]),length(axes[0]-axes[1]))+1;}
// Abramowitz and Stegun 7.1.26, absolute error below 1.5e-7.
float erfApprox(float x) {
  float t=1/(1+.3275911*abs(x));
  return sign(x)*(1-((((1.061405429*t-1.453152027)*t+1.421413741)*t-.284496736)*t+.254829592)*t*exp(-x*x));
}
// A slab of half width `h` at signed distance `d`, filtered by a Gaussian of sqrt(2) * sigma `s`.
float cardSlab(float d,float h,float s) {return .5*(erfApprox((h-d)/s)+erfApprox((h+d)/s));}
// Coverage at pixel offset `q` of a Card with half axes `axes`: the product of its two
// slabs, filtered by the one-pixel box (as a Gaussian of equal variance) and the depth of
// field Gaussian `sigma`. Exact for rectangles and energy-conserving; close for sheared
// parallelograms. Edge-on Cards thin out to nothing.
float cardCoverage(vec2 q,mat2 axes,float sigma) {
  vec2 a=axes[0],b=axes[1];float la=length(a),lb=length(b),area=abs(a.x*b.y-a.y*b.x);
  if(la<1e-6 || lb<1e-6 || area<1e-12)return 0;
  float s=sqrt(2*(sigma*sigma+1./12.));
  return cardSlab((b.x*q.y-b.y*q.x)/lb,area/lb,s)*cardSlab((a.x*q.y-a.y*q.x)/la,area/la,s);
}
// Screen half axes of an upright, camera-facing Sprite of half edge `radius` pixels (8.3):
// local Y points down the image like the artwork, turned in the image plane by the twist
// of `q` about the view direction (row `r3` is camera-forward depth). Bounded like a Card.
mat2 spriteAxes(vec4 q,vec4 r0,vec4 r1,vec4 r2,vec4 r3,vec4 point,float radius) {
  float w=dot(r2,point);vec2 ndc=vec2(dot(r0,point),dot(r1,point))/w;
  vec3 jx=r0.xyz-ndc.x*r2.xyz,jy=r1.xyz-ndc.y*r2.xyz,f=r3.xyz/max(length(r3.xyz),1e-30);
  vec3 u=jx-dot(jx,f)*f;
  vec4 twist=vec4(dot(q.xyz,f)*f,q.w);float n=length(twist);
  if(dot(u,u)<1e-30 || !(n>1e-12))return mat2(radius,0,0,radius);
  u=normalize(u);vec3 r=quatRotate(twist/n,u);
  float angle=atan(dot(jy,r),dot(jx,r))-atan(dot(jy,u),dot(jx,u)),c=cos(angle),s=sin(angle);
  return mat2(vec2(c,s),vec2(-s,c))*radius;
}
// Streak particles (8.3): a capsule of half width `radius` pixels around a screen segment.
// Half vector, in target pixels, of the segment from a particle at `point` moving with
// `velocity` back to where it was `seconds` earlier (row `r2` gives clip w; the tail is
// clipped in front of the camera plane). Longer than `limit` pixels, it keeps its head and
// shortens its tail. Zero for particles at rest.
vec2 streakHalf(vec4 r0,vec4 r1,vec4 r2,vec4 point,vec3 velocity,float seconds,vec2 pixels,float limit) {
  vec3 back=velocity*seconds;float w=dot(r2,point),dw=dot(r2.xyz,back);
  vec4 tail=point-vec4(back*(dw>.99*w?.99*w/dw:1),0);
  vec2 d=.5*pixels*(vec2(dot(r0,point),dot(r1,point))/w-vec2(dot(r0,tail),dot(r1,tail))/dot(r2,tail));
  float len=length(d);
  if(any(isnan(d)) || any(isinf(d)) || !(len>1e-6))return vec2(0);
  return .5*d*min(1,limit/len);
}
// Coverage at pixel offset `q` from the middle of a Streak with half vector `h`: the distance
// to the segment filtered across it like a Card slab, by the one-pixel box (as a Gaussian of
// equal variance) and the depth of field Gaussian `sigma`. Exact along the body, close at
// the round ends; a Disc of the same edge when `h` is zero.
float streakCoverage(vec2 q,vec2 h,float radius,float sigma) {
  float hh=dot(h,h),t=hh>1e-12?clamp(dot(q,h)/hh,-1.,1.):0.;
  return cardSlab(length(q-t*h),radius,sqrt(2*(sigma*sigma+1./12.)));
}
