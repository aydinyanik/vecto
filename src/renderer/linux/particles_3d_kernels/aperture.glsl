// Aperture bokeh (particles-3d.md 8.4): Point, Disc and Glow footprints convolved with the
// camera iris instead of the Gaussian, without sampling.
//
// The iris block (particles_3d_aperture.hpp; word 53 holds its offset, 0 for Gaussian bokeh)
// holds the shape, then the moments J(t) = integral of r(theta)^(2 - 2t) over the angle,
// r being the iris's radial extent in direction theta. Along each direction the footprint
// is the profile convolved with the round lens of radius a = R r(theta) (offline tables
// after the Gaussian ones, conserving the source's mass at every radius), scaled by
// 2 pi r^(2 - 2t) / J(t). Summed over directions that conserves the mass exactly for any t;
// t = rho / (rho + R) blends from a small source (t = 0: the plateau is uniform over the
// iris) to a large one (t = 1: the source keeps its value inside). Sampled output places
// its aperture points in the iris instead and keeps the Gaussian residual.
uint apertureBlock(){return work[29]==0u?work[53]:0u;}
float apertureWord(uint b,uint k){return uintBitsToFloat(work[b+k]);}
// The iris's radial extent along o (y down; Rotation 0 has a corner pointing up).
float apertureRadial(uint b,vec2 o){
  if(o==vec2(0))o=vec2(0,-1);
  vec2 x=o/vec2(apertureWord(b,3u),apertureWord(b,4u));
  float distance=length(x),sides=apertureWord(b,0u),gauge=distance;
  if(sides!=0){
    float c=apertureWord(b,1u),s=apertureWord(b,2u);
    vec2 t=vec2(c*x.x+s*x.y,c*x.y-s*x.x);
    float sector=6.2831853/sides,theta=atan(t.x,-t.y);
    float phi=cos(theta-sector*(floor(theta/sector)+.5));
    float h=apertureWord(b,7u),m=apertureWord(b,6u);
    if(h==0)gauge=distance*phi/apertureWord(b,5u);
    else{float q=m*(2*h-m);gauge=distance*(h*phi-sqrt(max(h*h*phi*phi-q,0)))/q;}
  }
  return length(o)/max(gauge,1e-30);
}
float apertureMoment(uint b,float t){
  float f=clamp(t,0,1)*16;uint k=min(uint(f),15u);
  return mix(apertureWord(b,8u+k),apertureWord(b,9u+k),f-float(k));
}
const uint kApertureDisc=33u*33u*257u+65u*257u,kApertureSmooth=2u*33u*33u*257u+65u*257u;
float apertureDiscTable(vec3 coordinate){
  vec3 q=clamp(coordinate,0,1)*vec3(32,32,256);
  uvec3 lo=min(uvec3(q),uvec3(31,31,255));vec3 f=q-vec3(lo);
  uint at=kApertureDisc+(lo.x*33u+lo.y)*257u+lo.z;
  return mix(mix(dofLine(at,f.z),dofLine(at+257u,f.z),f.y),
      mix(dofLine(at+33u*257u,f.z),dofLine(at+34u*257u,f.z),f.y),f.x);
}
float apertureSmoothTable(vec2 coordinate){
  vec2 q=clamp(coordinate,0,1)*vec2(64,256);
  uvec2 lo=min(uvec2(q),uvec2(63,255));vec2 f=q-vec2(lo);
  uint at=kApertureSmooth+lo.x*257u+lo.y;
  return mix(dofLine(at,f.y),dofLine(at+257u,f.y),f.x);
}
// The profile convolved with the unit-mass round lens of radius a, at distance d.
float roundLensWeight(float d,vec4 profile,float support,float a){
  if(a<1e-5)return baseWeight(d,profile,support);
  if(profile.x>.5 && profile.x<1.5){
    float radius=profile.y*support,edge=.5*profile.w*support+a;
    float delta=(d-radius)/edge;
    if(delta>=1)return 0;if(delta<=-1)return 1;
    float area=sourceMass(profile)*support*support;
    return apertureDiscTable(vec3(radius/(radius+edge),.5*profile.w*support/edge,(delta+1)*.5))*area/(area+a*a);
  }
  if(d>=support+a)return 0;
  float area=((1-exp(-4.5))/4.5-exp(-4.5))/(1-exp(-4.5))*support*support;
  return apertureSmoothTable(vec2(a/(support+a),d/(support+a)))*area/(area+a*a)*profile.z;
}
// Layer pixels throughout. A source nearer than the focus plane sees the iris mirrored
// through the centre, as the sampled lens does.
float apertureWeight(uint b,vec2 q,vec4 profile,float support,float sigma,bool near){
  float R=1.41421356*sigma;
  if(R<1e-5)return baseWeight(length(q),profile,support);
  vec2 o=near?-q:q;float r=apertureRadial(b,o);
  bool disc=profile.x>.5 && profile.x<1.5;
  float rho=disc?profile.y*support:support/3,t=rho/(rho+R);
  float gain=6.2831853*pow(r,2-2*t)/apertureMoment(b,t);
  float a=R*r,d=length(q);
  // A filter of one layer pixel across the iris edge where the source's own edge is sharper;
  // each radius conserves the mass, so their mean does too.
  float soft=disc?profile.w*support:support/3,h=.5*clamp(1-soft,0,1);
  if(h<.01)return gain*roundLensWeight(d,profile,support,a);
  return gain*(.25*roundLensWeight(d,profile,support,max(a-h,0))+.5*roundLensWeight(d,profile,support,a)+
      .25*roundLensWeight(d,profile,support,a+h));
}
// Point, Disc and Glow footprints at offset q under either bokeh.
float roundWeight(vec2 q,vec4 profile,float support,float sigma,float depth){
  uint b=apertureBlock();
  if(b==0u)return blurredWeight(length(q),profile,support,sigma);
  return apertureWeight(b,q,profile,support,sigma,depth<uintBitsToFloat(work[33]));
}
