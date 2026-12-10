// Speed operators (particles-3d.md 7.4) follow each tick's colliders; metadata word 29 is
// the first record and word 30 ends them. Words: stride, mode (Limit, Set, Scale), two values, population count,
// population flags and the Condition word. Speed is measured in artboard units relative to the simulation
// frame and changes only the length of the velocity, in hierarchy order.
void speedStep(uint tick,inout vec3 velocity,float dt,uint flags) {
  uint first=table[tickMeta(tick)+29],end=table[tickMeta(tick)+30];
  if(first==end || dt<=0)return;
  float speed=length(worldVector(tick,velocity)),target=speed;
  if(speed==0)return; // At rest: no direction to keep.
  uint population=(flags>>2)&0x1fffffu;
  for(uint o=first;o<end;o+=table[o]) {
    uint count=table[o+4];
    if(count!=0 && (population>=count || uintBitsToFloat(table[o+5+population])==0) || !gate(o))continue;
    float a=uintBitsToFloat(table[o+2]);
    if(table[o+1]==0u)target=min(max(target,a),uintBitsToFloat(table[o+3])); // Maximum wins.
    else if(table[o+1]==1u)target=a;
    else target*=a>0?exp2(dt*log2(a)):0; // Scale per second, independent of the step length.
  }
  velocity*=target/speed;
}
