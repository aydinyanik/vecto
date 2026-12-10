// Tick metadata: start/end/duration/mode, two affine 3x4 matrices, then the offsets of
// the first collider (ending the tick's forces), Speed, Kill, Spin/Align, Follow Path,
// Repel/Flock, Change Group, Grid Flow, Avoid, Follow Surface, Form and Condition record; each ends the records before it,
// the next tick's offset the last. Every operator record ends with its Condition word
// (condition.glsl).
uint tickMeta(uint tick) {return p.ticks.w+1+tick*40;}
float tickValue(uint tick,uint word) {return uintBitsToFloat(table[tickMeta(tick)+word]);}
vec3 frameMap(uint tick,uint word,vec3 v,float w) {
  uint o=tickMeta(tick)+word;vec4 q=vec4(v,w);
  return vec3(dot(vec4(uintBitsToFloat(table[o]),uintBitsToFloat(table[o+1]),uintBitsToFloat(table[o+2]),uintBitsToFloat(table[o+3])),q),
    dot(vec4(uintBitsToFloat(table[o+4]),uintBitsToFloat(table[o+5]),uintBitsToFloat(table[o+6]),uintBitsToFloat(table[o+7])),q),
    dot(vec4(uintBitsToFloat(table[o+8]),uintBitsToFloat(table[o+9]),uintBitsToFloat(table[o+10]),uintBitsToFloat(table[o+11])),q));
}
bool localTick(uint tick) {return table[tickMeta(tick)+3]!=0;}
void enterFrame(uint tick,inout vec3 position,inout vec3 velocity,inout uint local) {
  uint target=localTick(tick)?1u:0u;
  if((local&1u)!=target) {
    uint matrix=target!=0?16u:4u;
    position=frameMap(tick,matrix,position,1);velocity=frameMap(tick,matrix,velocity,0);
  }
  local=(local&~1u)|target;
}
vec3 worldPoint(uint tick,vec3 point) {return localTick(tick)?frameMap(tick,4,point,1):point;}
vec3 worldVector(uint tick,vec3 v) {return localTick(tick)?frameMap(tick,4,v,0):v;}
vec3 localVector(uint tick,vec3 v) {return localTick(tick)?frameMap(tick,16,v,0):v;}

// Population occupies flags bits 2..30 (bit 31 is Stick); the table follows remap knots.
float groupWeight(uint offset,uint flags) {
  uint start=offset+110u+6u*table[offset+109u],count=table[start],group=(flags>>2)&0x1fffffu;
  return count==0u?1.0:(group<count?uintBitsToFloat(table[start+1u+group]):0.0);
}
