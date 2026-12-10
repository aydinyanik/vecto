// The Field program interpreter (particles-3d.md 7.5, shader-graph.md 6.6): one Field stack in
// the words of particles_3d_fields.cpp, read at a 3D point. Shared by field.comp and, pasted by
// tools/shader_graph/generate_materials.py, the Material graph Filament packages; the C++ twin is
// include/vecto/core/shader_field_program.hpp. Keep the three in step. Literals are explicit
// (no implicit int conversion) because Filament compiles it as GLSL ES.
//
// The consumer defines, before including this file:
//   uint fieldWord(uint o)                             word o of the table holding the program
//   float fieldNoise(uint base,uint op,vec3 local)     a Noise source at its noise-domain point
//   float fieldPath(uint op,vec3 local,uint knots)     a Path source in its table's frame
// Particle inputs (velocity, age, lifetime, identity) are zero where the consumer has none.

const uint fieldDepth=8u;
float fieldStackValue[fieldDepth],fieldStackMask[fieldDepth];
bool fieldHasValue[fieldDepth],fieldHasMask[fieldDepth];

float fieldFloat(uint o) {return uintBitsToFloat(fieldWord(o));}
uint fieldMixbits(uint n) {n^=n>>16u;n*=0x7feb352du;n^=n>>15u;n*=0x846ca68bu;return n^(n>>16u);}

// Same bracketed cubic inversion as evaluate_spline_profile (turbulence.glsl splineProfile).
float fieldProfile(uint first,uint count,float position) {
  uint last=first+(count-1u)*6u;
  float x=clamp(position,0.0,1.0);
  if(x<=fieldFloat(first))return fieldFloat(first+1u);
  if(x>=fieldFloat(last))return fieldFloat(last+1u);
  uint end=first+6u;
  while(end<last && fieldFloat(end)<x)end+=6u;
  uint start=end-6u;float span=fieldFloat(end)-fieldFloat(start);
  x=(x-fieldFloat(start))/span;float t=x;
  float outX=fieldFloat(start+4u),inX=fieldFloat(end+2u);
  if(outX!=span/3.0 || inX!=-span/3.0) {
    float c=3.0*outX/span,b=3.0*(1.0+inX/span)-2.0*c,a=1.0-b-c;
    float low=0.0,high=1.0;
    for(int iteration=0;iteration<40;++iteration) {
      float error=((a*t+b)*t+c)*t-x;if(error==0.0)break;
      if(error<0.0)low=t;else high=t;
      float derivative=(3.0*a*t+2.0*b)*t+c,next=(low+high)*.5;
      if(iteration<8 && derivative>0.0) {
        float candidate=t-error/derivative;
        if(candidate>low && candidate<high)next=candidate;
      }
      bool converged=abs(next-t)<=1e-12;t=next;if(converged)break;
    }
  }
  float u=1.0-t,a=fieldFloat(start+1u),d=fieldFloat(end+1u);
  return u*u*u*a+3.0*u*u*t*(a+fieldFloat(start+5u))+3.0*u*t*t*(d+fieldFloat(end+3u))+t*t*t*d;
}

// The CPU FieldLayerProgram::operation; a non-finite result keeps the current value.
float fieldOperation(float c,float o,uint mode) {
  float r=c;
  if(mode==0u)r=c+o;
  else if(mode==1u)r=c-o;
  else if(mode==2u)r=c*o;
  else if(mode==3u) {if(abs(o)>1e-12)r=c/o;}
  else if(mode==4u)r=min(c,o);
  else if(mode==5u)r=max(c,o);
  else if(mode==6u)r=abs(c-o);
  else if(mode==7u)r=c+o-2.0*c*o;
  else if(mode==8u)r=o;
  else if(mode==9u)r=(c+o)*.5;
  else if(mode==10u) {if(c>=0.0 || fract(o)==0.0)r=pow(c,o);}
  return isnan(r) || isinf(r)?c:r;
}
vec4 fieldRow(uint o) {return vec4(fieldFloat(o),fieldFloat(o+1u),fieldFloat(o+2u),fieldFloat(o+3u));}
float fieldProperty(uint op,vec3 world,vec3 velocity,float age,float lifetime,uint low,uint high) {
  uint read=fieldWord(op+13u),component=fieldWord(op+14u);
  float value=0.0;
  if(read==0u)value=age;
  else if(read==1u)value=lifetime>0.0?age/lifetime:0.0;
  else if(read==2u)value=lifetime;
  else if(read==3u)value=max(0.0,lifetime-age);
  else if(read==6u)value=float(fieldMixbits(fieldMixbits(low^0x6c656966u)^high)>>8u)*(1.0/16777216.0);
  else {
    vec3 v=read==4u?world+vec3(fieldFloat(op+28u),fieldFloat(op+29u),fieldFloat(op+30u)):velocity/fieldFloat(op+18u);
    value=component<3u?v[component]:length(v);
  }
  float a=fieldFloat(op+16u),b=fieldFloat(op+17u);
  if(a==b)return value>=b?1.0:0.0;
  return clamp((value-a)/(b-a),0.0,1.0);
}
float fieldSource(uint base,uint op,vec3 world,vec3 velocity,float age,float lifetime,uint low,uint high) {
  uint kind=fieldWord(op+10u);float raw=0.0;
  if(kind==7u)raw=fieldFloat(op+13u);
  else if(kind==5u)raw=float(fieldMixbits(fieldMixbits(low^fieldWord(op+13u))^high)>>8u)*(1.0/16777216.0);
  else if(kind==6u)raw=fieldProperty(op,world,velocity,age,lifetime,low,high);
  else {
    vec4 q=vec4(world,1.0);
    vec3 local=vec3(dot(fieldRow(op+16u),q),dot(fieldRow(op+20u),q),dot(fieldRow(op+24u),q));
    if(kind==8u)raw=fieldPath(op,local,fieldWord(op+12u));
    else if(kind==4u)raw=fieldNoise(base,op,local);
    else {
      vec3 n=local/vec3(fieldFloat(op+28u),fieldFloat(op+29u),fieldFloat(op+30u));
      if(kind==0u)raw=.5-n.x;
      else if(kind==1u)raw=1.0-length(local)/(max(fieldFloat(op+28u),fieldFloat(op+29u))*.5);
      else if(kind==2u)raw=1.0-2.0*length(n);
      else raw=1.0-2.0*max(abs(n.x),max(abs(n.y),abs(n.z)));
      raw=clamp(raw,0.0,1.0);
    }
  }
  float input_=fieldWord(op+11u)!=0u?1.0-raw:raw;
  uint knots=fieldWord(op+12u);
  return clamp(knots!=0u?fieldProfile(op+32u,knots,input_):input_,0.0,1.0);
}
// The stack at `base` from `initial` (1 for an influence, else the property's sampled value):
// the value times the clamped mask, as the CPU FieldLayerProgram reads a target.
float fieldStack(uint base,float initial,vec3 world,vec3 velocity,float age,float lifetime,uint low,uint high) {
  uint depth=0u,op=base+1u;
  fieldStackValue[0]=initial;fieldStackMask[0]=1.0;fieldHasValue[0]=false;fieldHasMask[0]=false;
  for(uint n=0u,count=fieldWord(base);n<count;++n,op+=fieldWord(op)) {
    uint code=fieldWord(op+1u),blend=fieldWord(op+3u);
    bool values=fieldWord(op+2u)!=0u;
    if(code==1u) {
      ++depth;
      fieldStackValue[depth]=values?fieldStackValue[depth-1u]:0.0;fieldStackMask[depth]=1.0;
      fieldHasValue[depth]=false;fieldHasMask[depth]=false;
      continue;
    }
    float strength=fieldFloat(op+4u),low_=fieldFloat(op+5u),high_=fieldFloat(op+6u);
    if(code==2u) {
      // Close the group: its result applies to the scope around it.
      float childValue=fieldStackValue[depth],childMask=clamp(fieldStackMask[depth],0.0,1.0);
      bool childHasValue=fieldHasValue[depth],childHasMask=fieldHasMask[depth];
      float rawMask=fieldStackMask[depth];
      --depth;
      if(values && !childHasValue)continue;
      if(!values && !childHasMask && !childHasValue)continue;
      float c=values?fieldStackValue[depth]:fieldStackMask[depth];
      float next=values?c+childMask*(childValue-c):fieldOperation(c,childHasValue?childValue*childMask:rawMask,blend);
      float mixed=c+strength*(next-c);
      if(!isnan(mixed) && !isinf(mixed)) {
        if(values)fieldStackValue[depth]=mixed;else fieldStackMask[depth]=mixed;
      }
      if(values)fieldHasValue[depth]=true;else fieldHasMask[depth]=true;
      continue;
    }
    float c=values?fieldStackValue[depth]:fieldStackMask[depth],next=c;
    if(code==0u) {
      float sampled=fieldSource(base,op,world,velocity,age,lifetime,low,high);
      next=fieldOperation(c,values?low_+(high_-low_)*sampled:sampled,blend);
    }
    else if(code==3u)next=fieldOperation(c,high_,blend);
    else if(code==4u)next=fieldProfile(op+10u,fieldWord(op+9u),c);
    else if(code==5u) {
      float a=fieldFloat(op+7u),extent=fieldFloat(op+8u)-a;
      if(abs(extent)>1e-12)next=low_+(c-a)/extent*(high_-low_);
    }
    else if(code==6u)next=clamp(c,min(low_,high_),max(low_,high_));
    else if(code==7u)next=1.0-c;
    float mixed=c+strength*(next-c);
    if(!isnan(mixed) && !isinf(mixed)) {
      if(values)fieldStackValue[depth]=mixed;else fieldStackMask[depth]=mixed;
    }
    if(values)fieldHasValue[depth]=true;else fieldHasMask[depth]=true;
  }
  return fieldStackValue[0]*clamp(fieldStackMask[0],0.0,1.0);
}
