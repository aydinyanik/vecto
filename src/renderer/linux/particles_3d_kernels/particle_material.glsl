// Materials on flat particles (docs/features/shader-graph.md 5.8, 7.4; SG-005): the Material a
// particle's appearance owner resolves, shaded once per particle. The includer declares the
// Frames buffer `table`.
//
// kParticleMaterial is a specialization constant: false in the pipelines systems without a
// Material use, so the driver removes everything below from them and their cost is unchanged;
// true in the pipelines a frame with a Material selects (particles_3d_vulkan.cpp).
//
// Look word 10 (life sample 0, word 2, which no kernel reads) holds the look's Material record
// in `table`, 0 without one. Record (append_render_records, particles_3d_simulate.cpp):
//   0-2 Base Color, 3 Opacity, 4-6 Emission (linear, times its Strength), 7 flags (bit 0 Unlit,
//   bit 1 orthographic camera, bit 2 from a nested object: Object copies keep their look), 8 program words in `table` (0: constants only), 9 its pool,
//   10-12 the eye (perspective) or the direction toward the camera (orthographic), 13 Object
//   Info Random of the 3D Particle System, 14-16 its origin, 18-29 the rows mapping stored
//   Local positions to World. World is the particle Field pass's frame: relative to the system's
//   stable origin (shader-graph.md 5.2).
layout(constant_id=0) const bool kParticleMaterial=false;

#define SG_HOST_HOOKS
#include "shader_program_opcodes.glsl"

uint sgProgramBase=0u;
uint sgPoolBase=0u;
uint sgFieldsBase=0u;

uvec2 sgCodeWord(int index){
  uint at=sgProgramBase+2u*uint(index);
  return uvec2(table[at],table[at+1u]);
}
vec4 sgPool(uint row){
  if(row>=SG_MAX_POOL_ROWS)return vec4(0);
  uint at=sgPoolBase+4u*row;
  return vec4(uintBitsToFloat(table[at]),uintBitsToFloat(table[at+1u]),uintBitsToFloat(table[at+2u]),uintBitsToFloat(table[at+3u]));
}
// Flat particles bind no Material textures (D10); the compiler folds texture nodes, so this
// only keeps the interpreter whole.
vec4 sgSampleSlot(uint slot,vec2 uv,vec2 dx,vec2 dy){return vec4(1);}

#include "shader_program.glsl"
#include "shader_program_flakes.glsl"
#include "shader_program_noise.glsl"

uint fieldWord(uint o){return table[sgFieldsBase+o];}
float fieldNoise(uint base,uint op,vec3 local){
  uint row=fieldWord(op+31u);
  return clamp((sgnSample(row,vec4(local,0),sgPool(row+2u).w,0u)+1)*.5,0,1);
}
float fieldPath(uint op,vec3 local,uint knots){return 0;}
#include "field_program.glsl"

struct ParticleShade{vec3 base;vec3 emission;float opacity;bool unlit;};

float materialFloat(uint o){return uintBitsToFloat(table[o]);}
vec3 materialVec3(uint o){return vec3(materialFloat(o),materialFloat(o+1u),materialFloat(o+2u));}

// The look's Material record, 0 without one (or in the pipelines without Materials).
uint particleMaterialRecord(uint look){return kParticleMaterial?table[look+10u]:0u;}

uint materialOutput(uint segment,uint slot){
  return table[sgProgramBase+SG_HEADER_WORDS+segment*SG_SEGMENT_WORDS+4u+slot];
}

// The particle's Base Color, Emission and Opacity (segment SG_SEGMENT_PARTICLE), or its Opacity
// alone (SG_SEGMENT_OPACITY, the shadow pass). `stored` and `velocity` are in the frame the
// particle is stored in (`local`: the system's Local frame); `low`/`high` its identity.
ParticleShade particleShade(uint record,uint segment,vec3 stored,bool local,vec3 velocity,float age,float life,uint low,uint high){
  ParticleShade shade;
  shade.base=materialVec3(record);
  shade.opacity=materialFloat(record+3u);
  shade.emission=materialVec3(record+4u);
  uint flags=table[record+7u];
  shade.unlit=(flags&1u)!=0u;
  sgProgramBase=table[record+8u];
  if(sgProgramBase==0u)return shade;
  sgPoolBase=table[record+9u];
  sgFieldsBase=sgProgramBase+table[sgProgramBase+9u];
  vec3 world=stored,direction=velocity;
  if(local){
    vec4 x=vec4(materialVec3(record+18u),materialFloat(record+21u));
    vec4 y=vec4(materialVec3(record+22u),materialFloat(record+25u));
    vec4 z=vec4(materialVec3(record+26u),materialFloat(record+29u));
    world=vec3(dot(x,vec4(stored,1)),dot(y,vec4(stored,1)),dot(z,vec4(stored,1)));
    direction=vec3(dot(x.xyz,velocity),dot(y.xyz,velocity),dot(z.xyz,velocity));
  }
  vec3 eye=materialVec3(record+10u);
  vec3 toward=(flags&2u)!=0u?eye:eye-world;
  float reach=length(toward);
  toward=reach>0?toward/reach:vec3(0,0,-1);
  // The particle as 5.8 describes it: its centre, the direction toward the camera as both
  // Normal and View Direction, UV (0.5, 0.5), the 3D Particle System as Object Info.
  sgInputPositionWorld=vec4(world,0);
  sgInputPositionObject=vec4(stored,0);
  sgInputNormal=vec4(toward,0);
  sgInputNormalObject=vec4(toward,0);
  sgInputViewDirection=vec4(toward,0);
  sgInputUv0=vec4(.5,.5,0,0);
  sgInputUv1=vec4(.5,.5,0,0);
  sgInputTangent=vec4(0);
  sgInputObjectRandom=vec4(materialFloat(record+13u));
  sgInputObjectPosition=vec4(materialVec3(record+14u),0);
  // Texture Coordinate (5.3): Generated is the centre of the particle's own box (as UV is its
  // centre); Camera and Window from the record's camera (particles_3d_materials.cpp, word 32).
  sgInputGenerated=vec4(.5,.5,.5,0);
  sgGeneratedScale=vec3(0);
  sgCameraRow0=vec4(materialVec3(record+32u),materialFloat(record+35u));
  sgCameraRow1=vec4(materialVec3(record+36u),materialFloat(record+39u));
  sgCameraRow2=vec4(materialVec3(record+40u),materialFloat(record+43u));
  sgCameraProjection=vec4(materialVec3(record+44u),materialFloat(record+47u));
  sgCameraMode=materialFloat(record+48u);
  sgInputBumpDxWorld=vec4(0);sgInputBumpDyWorld=vec4(0);
  sgInputBumpDxObject=vec4(0);sgInputBumpDyObject=vec4(0);
  sgInputBumpDxUv=vec4(0);sgInputBumpDyUv=vec4(0);
  // Light Path: a camera ray (the shadow pass sets sgRayType); its length is the eye distance
  // (0 for an orthographic camera or a shadow ray).
  bool seenByEye=(flags&2u)==0u && sgRayType==float(SG_RAY_CAMERA);
  sgInputRayLength=vec4(seenByEye?reach:0.0,0,0,0);
  for(uint k=0u;k<3u;++k){sgFootprintX[k]=vec2(0);sgFootprintY[k]=vec2(0);}
  sgParticleVelocity=direction;
  sgParticleAge=max(age,0);
  sgParticleLife=life;
  sgParticleId=float(low);
  sgParticleLow=low;
  sgParticleHigh=high;
  sgParticleRandom=float(fieldMixbits(fieldMixbits(low^SG_PARTICLE_RANDOM_SALT)^high)>>8u)*(1.0/16777216.0);
  uint segmentRecord=sgProgramBase+SG_HEADER_WORDS+segment*SG_SEGMENT_WORDS;
  sgRun(int(table[segmentRecord])/2,int(table[segmentRecord+1u]));
  uint base=materialOutput(segment,SG_OUTPUT_BASE_COLOR);
  uint emission=materialOutput(segment,SG_OUTPUT_EMISSION);
  uint opacity=materialOutput(segment,SG_OUTPUT_OPACITY);
  if(base!=SG_OUTPUT_NONE)shade.base=sgRead(base).rgb;
  if(emission!=SG_OUTPUT_NONE)shade.emission=sgRead(emission).rgb;
  if(opacity!=SG_OUTPUT_NONE)shade.opacity=sgRead(opacity).x;
  // Guard the composite: the interpreter keeps finite inputs finite, never negative light.
  shade.base=max(shade.base,vec3(0));
  shade.emission=max(shade.emission,vec3(0));
  shade.opacity=clamp(shade.opacity,0,1);
  return shade;
}
