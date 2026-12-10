// Trail lookup of one tick for the Avoid operators (particles-3d.md 7.4), in the grid buffer
// (binding 10) after the neighbour kernels are done with it. Words: a 64-word header (0: the
// longest Trail segment, 1: the longest step travel, both as float bits), 2^ids.y bucket
// heads, four words per slot (push slots.z) with the artboard position the particle heads for
// in this step (its step-start position moved by its step-start velocity) and whether it is
// simulated, then one word per node: the next node of its bucket, or zero. A node is one Trail
// segment: Trail by Trail in recording order, ring position by ring position, slot by slot.
// The segment of ring position r runs from the record at r back to the record before it; the
// ring position after the newest record stands for the piece between the newest record and
// where the particle heads, so two particles that reach one place in the same step see each
// other.
// Push ids.x is the Trail recording section of the simulation table (trails.comp), ids.y the
// bucket bits.
// Avoid records follow tick metadata word 36 up to word 37: stride, state channel, On
// Detection (Change Direction, Stop, Kill), If No Direction Is Free (Stop, Kill, Keep Going),
// flags (bit 0 Own Trail, bit 1 Avoid Trails), Detection Distance, Variation, Thickness, Turn
// Angle (radians), Max Tries, Seed, population count, population flags, the avoided objects
// (avoid_surface.glsl) and the Condition word.
uint avoidHeads() {return 64u;}
uint avoidSnapshots() {return 64u+(1u<<p.ids.y);}
uint avoidNodes() {return avoidSnapshots()+4u*p.slots.z;}
// Cells are wide enough that every segment within Thickness of a look-ahead has its midpoint
// in the 27 cells around the look-ahead's midpoint.
float avoidCellSize(uint tick) {
  float distance=0,thickness=0;
  for(uint o=table[tickMeta(tick)+36];o<table[tickMeta(tick)+37];o+=table[o]) {
    distance=max(distance,uintBitsToFloat(table[o+5u])*(1.+uintBitsToFloat(table[o+6u])));
    thickness=max(thickness,uintBitsToFloat(table[o+7u]));
  }
  float longest=uintBitsToFloat(grid[0]),travel=uintBitsToFloat(grid[1]);
  return max((.5*(max(distance,travel)+longest)+thickness)*1.001,1e-3);
}
ivec3 avoidCell(vec3 world,float size) {return ivec3(floor(world/size));}
uint avoidBucket(ivec3 cell) {
  uint n=uint(cell.x)*73856093u^uint(cell.y)*19349663u^uint(cell.z)*83492791u;
  n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;
  return n&((1u<<p.ids.y)-1u);
}
// A Trail record of a slot, in artboard space, with its time.
vec4 avoidSample(uint tick,uint samples,uint position,uint slot) {
  uint at=samples+4u*(position*p.slots.z+slot);
  vec3 point=vec3(uintBitsToFloat(trails[at]),uintBitsToFloat(trails[at+1u]),uintBitsToFloat(trails[at+2u]));
  return vec4(worldPoint(tick,point),uintBitsToFloat(trails[at+3u]));
}
