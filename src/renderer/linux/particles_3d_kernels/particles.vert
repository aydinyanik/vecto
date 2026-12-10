#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=0,binding=1,std430) readonly buffer State {uint channels[];};
layout(set=0,binding=2,std430) readonly buffer Frames {uint table[];};
layout(set=0,binding=7,std430) readonly buffer Batches {uint batches[];};
layout(set=0,binding=4,std430) readonly buffer Live {uint live[];};
layout(push_constant) uniform Push {
  vec4 x,y,w,depth,emission;
  uvec4 ids; // capacity, live count, completed tick, reserved
  vec4 clip,look;
} p;
layout(location=0) out vec2 uv;
layout(location=1) flat out vec4 emission;
layout(location=3) flat out float normal;
layout(location=2) flat out vec4 profile; // shape, geometric/support radius ratio, area weight, inverse support
layout(location=4) flat out vec4 card; // Card half axes in pixels (card.glsl), or a Streak's half vector and radius; profile.y is then its support
float channel(uint c,uint i) {return uintBitsToFloat(channels[c*p.ids.x+i]);}
vec4 row(uint offset) {return vec4(uintBitsToFloat(table[offset]),uintBitsToFloat(table[offset+1]),uintBitsToFloat(table[offset+2]),uintBitsToFloat(table[offset+3]));}
#include "appearance.glsl"
#include "kaleidoscope.glsl"
#include "particle_material.glsl"
// Independently animated thresholds never reorder or modify authored companions.
float visibilityWeight(uint look,float depth) {
  if(table[look+2060u]==0u)return 1;
  vec4 thresholds=row(look+2056u);
  float nearWeight=thresholds.y>thresholds.x?clamp((depth-thresholds.x)/(thresholds.y-thresholds.x),0,1):float(depth>thresholds.x);
  float farWeight=thresholds.w>thresholds.z?clamp((thresholds.w-depth)/(thresholds.w-thresholds.z),0,1):float(depth<thresholds.w);
  return nearWeight*farWeight;
}
void main() {
  // A handle: a particle slot or one of its Kaleidoscope copies (kaleidoscope.glsl).
  uint handle=live[4u+(batches[0]+255u)/256u+uint(gl_InstanceIndex)],i=handleSlot(handle);
  float birth=channel(6,i),life=channel(7,i),age=p.emission.x-birth;
  vec3 position=vec3(channel(0,i),channel(1,i),channel(2,i));
  vec3 velocity=vec3(channel(3,i),channel(4,i),channel(5,i));
  position+=velocity*max(0,p.emission.x-max(p.emission.y,birth));
  vec4 point=vec4(position,1);
  uint look=table[p.ids.w]+40u+((channels[10*p.ids.x+i]>>2u)&0x1fffffu)*2072u;
  vec4 settings=row(look),color=row(look+4u);
  float lifeIndex=clamp(age/max(life,1e-10),0,1)*255;
  uint lower=min(uint(lifeIndex),254u),lifeRow=look+8u+lower*8u;
  vec4 lifeSettings=mix(row(lifeRow),row(lifeRow+8u),lifeIndex-float(lower));
  vec4 lifeColor=mix(row(lifeRow+4u),row(lifeRow+12u),lifeIndex-float(lower));
  color.rgb=hueShift(look,i,baseColor(look,i)*lifeColor.rgb);settings.z*=lifeSettings.y*lifeColor.a*opacityScale(look,i);
  // A Material (shader-graph.md 5.8) replaces the look's color and opacity; this path is unlit,
  // so its Emission adds to the color.
  uint material=particleMaterialRecord(look);
  if(material!=0u){
    ParticleShade shade=particleShade(material,SG_SEGMENT_PARTICLE,position,(channels[10*p.ids.x+i]&1u)!=0u,velocity,
        age,life,channels[8u*p.ids.x+i],channels[9u*p.ids.x+i]);
    color.rgb=shade.base+shade.emission;settings.z=shade.opacity;
  }
  float radius=0.5*settings.x*lifeSettings.x*sizeScale(look,i)*sqrt(p.look.x*p.look.y);
      if(p.look.w!=0){radius=1;settings.w=0;}
      if(settings.w>6.5)settings.w=0; // Splat looks need the tiled path; here they draw as Points.
  float filterRadius=settings.w<0.5?sqrt(radius*radius+2.25):(settings.w<1.5?radius+0.5:radius);
  float energy=settings.w<0.5?radius*radius/max(filterRadius*filterRadius,1e-10):1;
  emission=vec4(color.rgb*settings.y,1)*settings.z;normal=color.a<.5?1:0;
  const vec2 corners[6]=vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
  uv=corners[gl_VertexIndex];
  uint projection=table[p.ids.w]+((channels[10*p.ids.x+i]&1u)!=0?16u:0u);
  vec4 rows[4]={row(projection),row(projection+4),row(projection+8),row(projection+12)};
  // A copy draws through its rows; this preview keeps or drops it by the particle centre.
  uint space=kaleidoHandleSpace(handle,channels[10*p.ids.x+i]);kaleidoRows(space,rows);
  bool kept=space!=0u;
  for(uint k=0u;kept && k<kaleidoPlaneCount(space);++k){vec4 plane=kaleidoPlane(space,k);kept=dot(plane.xyz,position)+plane.w>=0;}
  float w=dot(rows[2],point),depth=dot(rows[3],point);
  card=vec4(0);vec2 shift=vec2(0);
  if(settings.w>5.5 && w>0) {
    // A Streak's quad is centred on the middle of its segment (look words 2067-2068).
    shift=streakHalf(rows[0],rows[1],rows[2],point,velocity,uintBitsToFloat(table[look+2067u]),1/p.clip.zw,
        uintBitsToFloat(table[look+2068u])*sqrt(p.look.x*p.look.y));
    card=vec4(shift,radius,0);filterRadius=length(shift)+radius+1;energy=1;
  } else if(settings.w>2.5 && w>0) {
    // clip.zw is the inverse target size in pixels.
    // Sprites are upright plain squares in this reference path; the tiled path draws their artwork.
    vec4 turn=cardOrientation(look,i);
    mat2 axes=settings.w>3.5 && settings.w<4.5?spriteAxes(turn,rows[0],rows[1],rows[2],rows[3],point,radius):
        cardAxes(turn,rows[0],rows[1],rows[2],point,1/p.clip.zw,radius);
    if(settings.w>3.5 && settings.w<4.5 && kaleidoFlipped(space))axes[0]=-axes[0];
    card=vec4(axes[0],axes[1]);filterRadius=cardSupport(axes);energy=1;
  }
  profile=vec4(settings.w,settings.w>2.5?filterRadius:radius/max(filterRadius,1e-10),energy,1/max(filterRadius,1e-10));
  emission.rgb=depthFog(emission.rgb,emission.a,depth);
  float visibility=visibilityWeight(look,depth);emission*=visibility;
  gl_Position=vec4(dot(rows[0],point),dot(rows[1],point),0,w);
  gl_Position.xy+=(uv*filterRadius-shift)*2*p.clip.zw*w;
  // Dead particles listed for their trails draw no body.
  if(!kept || visibility<=0 || radius<=0 || age<0 || age>=life || (channels[10*p.ids.x+i]&2u)==0u || depth<p.clip.x || depth>p.clip.y || w<=0)gl_Position=vec4(2,2,2,1);
}
