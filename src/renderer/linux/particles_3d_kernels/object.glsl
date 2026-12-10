// Object emitters (4.2): births on a kind-3 table posed by their run's pose words
// (object_pose.glsl).
#include "object_pose.glsl"
// Whether the segment from `a` to `b` crosses the reference triangle at `t` (three corners).
bool objectCrosses(vec3 a,vec3 b,uint t) {
  vec3 p=vec3(objectWord(t),objectWord(t+1u),objectWord(t+2u));
  vec3 e1=vec3(objectWord(t+3u),objectWord(t+4u),objectWord(t+5u))-p,e2=vec3(objectWord(t+6u),objectWord(t+7u),objectWord(t+8u))-p;
  vec3 d=b-a,h=cross(d,e2);float det=dot(e1,h);
  if(det==0.)return false;
  vec3 s=a-p;float u=dot(s,h)/det;if(u<0. || u>1.)return false;
  vec3 q=cross(s,e1);float v=dot(d,q)/det;if(v<0. || u+v>1.)return false;
  float along=dot(e2,q)/det;
  return along>=0. && along<1.;
}
// A Volume birth (header emit 3): an equally likely entry, a Grid point or a uniform point in
// its cell; Random Exact tests a point in a cell the surface touches against that cell's
// triangles (the cell centre's side is known) and retries outside, its last attempt taking a
// cell whose centre is inside untested. The point (in the table's reference pose) moves with
// its binding vertex: un-posed by the vertex's reference skin and morphs, posed at both ends.
void objectVolume(uint source,uint pose,uint seed,float f,float span,out vec3 origin,out vec3 normal,out vec3 rate,out vec3 tint) {
  uint count=table[source],fill=table[source+13u],fast=table[source+14u];
  uint volume=source+table[source+12u],reference=source+table[source+15u];
  vec3 low=vec3(objectWord(volume),objectWord(volume+1u),objectWord(volume+2u));float cell=objectWord(volume+3u);
  uint records=volume+table[volume+4u],list=volume+table[volume+5u],triangles=volume+table[volume+6u];
  uint e=source+16u;vec3 point=vec3(0);
  for(uint attempt=0u;attempt<16u;++attempt) {
    uint s=seed+0x9e3779b9u*attempt;
    bool last=attempt==15u && fast>0u;
    uint range=fill==0u && !last?count:fast;
    e=source+16u+7u*min(uint(random(s+14u)*float(range)),range-1u);
    if(fill==2u){point=vec3(objectWord(e+2u),objectWord(e+3u),objectWord(e+4u));break;}
    uint packed=table[e+2u],surfaces=table[e+4u];
    vec3 corner=low+cell*vec3(float(packed&1023u),float((packed>>10u)&1023u),float(packed>>20u));
    point=corner+cell*vec3(random(s+17u),random(s+18u),random(s+19u));
    if(fill!=0u || last || surfaces==0u)break;
    vec3 centre=corner+.5*cell;bool inside=false;
    for(uint g=0u;g<surfaces && !inside;++g) {
      uint r=records+3u*(table[e+3u]+g);bool odd=table[r]!=0u;
      for(uint k=0u;k<table[r+2u];++k)if(objectCrosses(point,centre,triangles+9u*table[list+table[r+1u]+k]))odd=!odd;
      inside=odd;
    }
    if(inside)break;
  }
  uint part=table[e],v=table[e+1u];
  tint=objectColor(source,part,uvec3(v,v,v),vec3(1,0,0));
  vec4 q0,q1,q2,a0,a1,a2,b0,b1,b2;vec3 m,m0,m1;
  objectFrame(source,reference,part,v,0u,q0,q1,q2,m);
  mat3 linear=transpose(mat3(q0.xyz,q1.xyz,q2.xyz));float d=determinant(linear);
  vec3 offset=point-vec3(q0.w,q1.w,q2.w);
  vec3 rest=(abs(d)>1e-30?inverse(linear)*offset:offset)-m;
  objectFrame(source,pose,part,v,0u,a0,a1,a2,m0);objectFrame(source,pose,part,v,1u,b0,b1,b2,m1);
  vec4 h0=vec4(rest+m0,1),h1=vec4(rest+m1,1);
  vec3 p0=vec3(dot(a0,h0),dot(a1,h0),dot(a2,h0)),p1=vec3(dot(b0,h1),dot(b1,h1),dot(b2,h1));
  origin=mix(p0,p1,f);rate=span>0.?(p1-p0)/span:vec3(0);
  uint at=source+table[source+4u]+6u*v;
  vec3 n=vec3(objectWord(at+3u),objectWord(at+4u),objectWord(at+5u));
  vec3 posed=mix(vec3(dot(a0.xyz,n),dot(a1.xyz,n),dot(a2.xyz,n)),vec3(dot(b0.xyz,n),dot(b1.xyz,n),dot(b2.xyz,n)),f);
  normal=dot(posed,posed)>0.?normalize(posed):vec3(0,0,-1);
}
// A birth on the posed model at `birth` seconds: an alias-table entry, rejected by how much
// its area or length changed from the reference pose (the table's weights) so births stay
// even on the deforming model, then a uniform point on it. `rate` is the point's own motion
// in the emitter-local frame (its skin and morph deformation over the step).
vec3 objectTangent; // Edges: the edge's direction at the last birth (Branches), else zero.
void objectBirth(uint source,uint pose,uint seed,float birth,out vec3 origin,out vec3 normal,out vec3 rate,out vec3 tint) {
  objectTangent=vec3(0);
  uint count=table[source],mode=table[source+2u];
  float t0=objectWord(pose+2u),t1=objectWord(pose+3u),span=t1-t0;
  float f=span>0.?clamp((birth-t0)/span,0.,1.):0.;
  origin=vec3(0);normal=vec3(0,0,-1);rate=vec3(0);tint=vec3(-1);
  if(mode==3u){objectVolume(source,pose,seed,f,span,origin,normal,rate,tint);return;}
  for(uint attempt=0u;attempt<8u;++attempt) {
    uint s=seed+0x9e3779b9u*attempt;
    float pick=random(s+14u)*float(count);uint entry=min(uint(pick),count-1u);
    uint e=source+16u+7u*entry;
    if(random(s+15u)>=objectWord(e))e=source+16u+7u*table[e+1u];
    uint part=table[e+2u];
    vec3 n0,n1,m0,m1,k0,k1;
    vec3 a0=objectVertex(source,pose,part,table[e+3u],0u,n0),a1=objectVertex(source,pose,part,table[e+3u],1u,n1);
    vec3 a=mix(a0,a1,f),an=mix(n0,n1,f),at=span>0.?(a1-a0)/span:vec3(0);
    if(mode==2u) {
      origin=a;rate=at;if(dot(an,an)>0.)normal=normalize(an);
      tint=objectColor(source,part,uvec3(table[e+3u]),vec3(1,0,0));
      return;
    }
    vec3 b0=objectVertex(source,pose,part,table[e+4u],0u,m0),b1=objectVertex(source,pose,part,table[e+4u],1u,m1);
    vec3 b=mix(b0,b1,f),bn=mix(m0,m1,f),bt=span>0.?(b1-b0)/span:vec3(0);
    float u=random(s+3u),v=random(s+4u),measure;
    if(mode==1u) {
      origin=mix(a,b,u);rate=mix(at,bt,u);objectTangent=b-a;
      vec3 side=an+bn;if(dot(side,side)>0.)normal=normalize(side);
      measure=length(b-a);
      tint=objectColor(source,part,uvec3(table[e+3u],table[e+4u],table[e+4u]),vec3(1.-u,u,0));
    } else {
      vec3 c0=objectVertex(source,pose,part,table[e+5u],0u,k0),c1=objectVertex(source,pose,part,table[e+5u],1u,k1);
      vec3 c=mix(c0,c1,f),ct=span>0.?(c1-c0)/span:vec3(0);
      if(u+v>1.){u=1.-u;v=1.-v;}
      origin=a+u*(b-a)+v*(c-a);rate=at+u*(bt-at)+v*(ct-at);
      tint=objectColor(source,part,uvec3(table[e+3u],table[e+4u],table[e+5u]),vec3(1.-u-v,u,v));
      vec3 face=cross(b-a,c-a);measure=.5*length(face);
      if(dot(face,face)>0.)normal=normalize(face);
    }
    // Accept in proportion to the posed measure (up to twice the reference); the last
    // attempt always births.
    if(attempt==7u || random(s+16u)*2.*objectWord(e+6u)<=measure)return;
  }
}
