// Conditions (particles-3d.md 4.3). Every operator record ends with the table offset of its
// nearest Condition record, or zero. Condition records follow tick metadata word 39 up to
// the next tick's offset. Words: stride, property (Chance Only, Age, Life, Speed, Position,
// Velocity, Collisions, Collided, Died, Field, Avoided), extract (X, Y, Z, Length; Field: its bit in the
// Condition lane, already compared by field.comp), comparison (Greater, Less, Equal, Not Equal,
// Between, Outside), combine (And, Or, Xor, Not), bypass, value, value 2, tolerance, chance,
// seed, start-from-world pose (11-22), chain length (23), then the offsets of the chain's
// records, outermost first, ending with this one.
// The particle's step-start state the tests read, in artboard units; set once per particle
// with conditionStart before its step.
vec3 conditionPosition,conditionVelocity;
float conditionAge,conditionLife;
uint conditionLow,conditionHigh,conditionFlags;
bool conditionDied; // Only events.comp's last test of a dying particle sets it.
uint conditionFields=0u; // This particle's Condition lane. events.comp has none: Field tests fail there.
// An Avoid operator made the particle react during the last step (avoid.glsl); the step kernels set it.
bool conditionAvoided=false;
void conditionStart(vec3 position,vec3 velocity,float age,float lifetime,uint low,uint high,uint flags) {
  conditionPosition=position;conditionVelocity=velocity;conditionAge=age;
  conditionLife=age/max(lifetime,1e-6);conditionLow=low;conditionHigh=high;conditionFlags=flags;conditionDied=false;
}
float conditionWord(uint o) {return uintBitsToFloat(table[o]);}
vec3 conditionMap(uint o,vec3 v,float w) {
  vec4 q=vec4(v,w);
  return vec3(dot(vec4(conditionWord(o),conditionWord(o+1),conditionWord(o+2),conditionWord(o+3)),q),
      dot(vec4(conditionWord(o+4),conditionWord(o+5),conditionWord(o+6),conditionWord(o+7)),q),
      dot(vec4(conditionWord(o+8),conditionWord(o+9),conditionWord(o+10),conditionWord(o+11)),q));
}
uint conditionHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
bool conditionCompare(uint r,float value) {
  float a=conditionWord(r+6u),b=conditionWord(r+7u),tolerance=conditionWord(r+8u);
  uint comparison=table[r+3u];
  if(comparison==0u)return value>a;
  if(comparison==1u)return value<a;
  if(comparison==2u)return abs(value-a)<=tolerance;
  if(comparison==3u)return abs(value-a)>tolerance;
  bool inside=value>=min(a,b) && value<=max(a,b);
  return comparison==4u?inside:!inside;
}
// One Condition's own test, Chance included; Position and Velocity in its step-start frame.
bool conditionTest(uint r) {
  uint property=table[r+1u];bool pass=true;
  if(property==7u)pass=(conditionFlags&0x40000000u)!=0u; // Hit during the last step.
  else if(property==8u)pass=conditionDied;
  else if(property==9u)pass=(conditionFields>>table[r+2u]&1u)!=0u;
  else if(property==10u)pass=conditionAvoided;
  else if(property!=0u) {
    float value;
    if(property==6u)value=float((conditionFlags>>23)&127u);
    else if(property==1u)value=conditionAge;
    else if(property==2u)value=conditionLife;
    else if(property==3u)value=length(conditionVelocity);
    else {
      vec3 v=property==4u?conditionMap(r+11u,conditionPosition,1):conditionMap(r+11u,conditionVelocity,0);
      uint extract=table[r+2u];value=extract==3u?length(v):v[extract];
    }
    pass=conditionCompare(r,value);
  }
  // Chance picks a fixed share of particles from their identity and the Seed.
  float chance=conditionWord(r+9u);
  if(pass && chance<1)
    pass=float(conditionHash(conditionHash(conditionLow^table[r+10u])^conditionHigh)>>8)*(1.0/16777216.0)<chance;
  return pass;
}
// Whether a Died test is in the chain of the Condition record at `c`.
bool conditionTestsDeath(uint c) {
  for(uint k=0u,n=table[c+23u];k<n;++k)if(table[table[c+24u+k]+1u]==8u)return true;
  return false;
}
// Whether this particle passes the Condition record at `c`: its chain, each test combined
// with the result of the Conditions outside it. Bypassed tests are skipped.
bool conditionPasses(uint c) {
  bool result=true,first=true;
  for(uint k=0u,n=table[c+23u];k<n;++k) {
    uint r=table[c+24u+k];if(table[r+5u]!=0u)continue;
    bool test=conditionTest(r);uint combine=table[r+4u];
    if(first){result=combine==3u?!test:test;first=false;}
    else if(combine==0u)result=result && test;
    else if(combine==1u)result=result || test;
    else if(combine==2u)result=result!=test;
    else result=result && !test;
  }
  return result;
}
// Whether the operator record at `o` acts on this particle: its nearest Condition passes.
bool gate(uint o) {
  uint c=table[o+table[o]-1u];
  return c==0u || conditionPasses(c);
}
bool forceGate(uint o) {
  uint c=table[o+15u];
  return c==0u || conditionPasses(c);
}
