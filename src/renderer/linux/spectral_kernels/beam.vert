#version 450
#extension GL_GOOGLE_include_directive : require
#include "types.glsl"
layout(location=0) out vec3 color;
// Signed transverse distance, geometric width, reconstruction width, flux width.
layout(location=1) out vec4 footprint;
layout(location=2) out float path_distance;
layout(location=3) flat out vec4 pulse;
float cross2(vec2 a,vec2 b) {return a.x*b.y-a.y*b.x;}
float spectral_width(Segment current,uint ray,uint step,vec2 normal,bool end) {
  uint wave=ray%p.samples.z;float result=0;
  for(int side=-1;side<=1;side+=2) {
    if((side<0 && wave==0) || (side>0 && wave+1==p.samples.z)) continue;
    uint next=side<0?ray-1:ray+1;
    Segment neighbor=segments[next*p.samples.w+step];
    if(!same_history(current,neighbor) || !continuous_surface(current.route.y,neighbor.route.y)) continue;
    vec2 delta=end?pixel(neighbor.b)-pixel(current.b):pixel(neighbor.a)-pixel(current.a);
    result+=abs(dot(delta,normal))*.5;
  }
  return result;
}
float segment_length(Segment s) {
  vec2 delta=s.b-s.a;
  return length(vec2(dot(p.to_pixel_x.xy,delta),dot(p.to_pixel_y.xy,delta)))*p.to_pixel_x.w;
}
void empty_vertex() {
  gl_Position=vec4(0,0,0,1);color=vec3(0);footprint=vec4(0,1,1,0);
  path_distance=0;pulse=vec4(0);
}
void main() {
  uint index=uint(gl_VertexIndex)/12,half_index=(uint(gl_VertexIndex)%12)/6,corner=uint(gl_VertexIndex)%6;
  uint ray=index/p.samples.w,step=index%p.samples.w;
  Segment a=segments[index];
  if((connections[ray]&(1U<<step))==0 || all(equal(a.color.rgb,vec3(0)))) {empty_vertex();return;}
  Segment b=segments[index+p.samples.z*p.samples.w];
  bool clipped=!continuous_surface(a.route.y,b.route.y);
  if(clipped) {
    float la=length(a.b-a.a),lb=length(b.b-b.a),nearest=min(la,lb);
    a.b=a.a+(a.b-a.a)*(nearest/max(la,1e-12));
    b.b=b.a+(b.b-b.a)*(nearest/max(lb,1e-12));
  }
  vec2 aa=pixel(a.a),ab=pixel(b.a),ba=pixel(a.b),bb=pixel(b.b);
  float distance_a=uintBitsToFloat(a.route.w),distance_b=uintBitsToFloat(b.route.w);
  vec4 distances=vec4(distance_a,distance_b,distance_b+segment_length(b),distance_a+segment_length(a));
  vec2 d0=ba-aa,d1=bb-ab;float denominator=cross2(d0,d1);
  float t=abs(denominator)>1e-6?cross2(ab-aa,d1)/denominator:-1;
  float u=abs(denominator)>1e-6?cross2(ab-aa,d0)/denominator:-1;
  bool focus=t>0 && t<1 && u>0 && u<1;
  if(half_index==1 && !focus) {empty_vertex();return;}
  uint light_index=ray/(p.samples.y*p.samples.z);
  pulse=lights[light_index].pulse;
  vec2 aperture=lights[light_index].origin.zw*2/float(p.samples.y-1);
  float initial=max(1e-6,length(vec2(dot(p.to_pixel_x.xy,aperture),dot(p.to_pixel_y.xy,aperture))));
  vec2 direction=(d0+d1)/max(length(d0+d1),1e-8);vec2 normal=vec2(-direction.y,direction.x);
  float start_signed=dot(ab-aa,normal),end_signed=dot(bb-ba,normal);
  float start_width=abs(start_signed),end_width=abs(end_signed);
  float start_filter=1,end_filter=1;
  if(!clipped) {
    start_filter=max(1,.5*(spectral_width(a,ray,step,normal,false)+spectral_width(b,ray+p.samples.z,step,normal,false)));
    end_filter=max(1,.5*(spectral_width(a,ray,step,normal,true)+spectral_width(b,ray+p.samples.z,step,normal,true)));
  }
  float start_sign=start_signed<0?-1:1,end_sign=end_signed<0?-1:1;
  if(focus) {
    vec2 position=aa+d0*t;
    vec2 focus_distance=vec2(mix(distances.x,distances.w,t),mix(distances.y,distances.z,u));
    float focus_filter=mix(start_filter,end_filter,(t+u)*.5);
    if(half_index==0) {ba=position;bb=position;distances.zw=focus_distance.yx;end_width=0;end_filter=focus_filter;end_sign=start_sign;}
    else {aa=position;ab=position;distances.xy=focus_distance;start_width=0;start_filter=focus_filter;start_sign=end_sign;}
  }
  aa-=normal*(start_sign*start_filter*.5);ab+=normal*(start_sign*start_filter*.5);
  ba-=normal*(end_sign*end_filter*.5);bb+=normal*(end_sign*end_filter*.5);
  vec2 vertices[4]=vec2[4](aa,ab,bb,ba);uint corners[6]=uint[6](0,1,2,0,2,3);
  uint which=corners[corner];bool start=which<2;
  float width=start?start_width:end_width,filter_width=start?start_filter:end_filter;
  float side=which==0 || which==3?-1:1;
  footprint=vec4(side*(start?start_sign:end_sign)*(width+filter_width)*.5,width,filter_width,initial);
  color=(a.color.rgb+b.color.rgb)*.5;
  path_distance=distances[which];
  vec2 position=vertices[which];
  gl_Position=vec4(position/vec2(p.extent.xy)*2-1,0,1);
}
