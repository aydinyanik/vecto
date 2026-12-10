// Neighbour grid buffer (binding 10) shared by grid.comp and neighbours.comp. Words: a
// 64-word header (digit totals at kGridBins), then per slot (push slots.z) the cell key and
// two ping-pong index lists, the digit histograms (16 per block of 256 slots), and per hash
// bucket (2^ids.y) the first and the end position of its particles in the sorted list, then
// per sorted position the particle's body: artboard position xyz, population, velocity xyz
// and a spare word, so neighbour visits read adjacent memory.
// Push ids.x is the number of 4-bit digits sorted, so an even count ends in the first list.
// Repel and Flock records follow tick metadata word 33 up to word 34:
// stride, role (0 Repel, 1 Flock), mode (0 Exact, 1 Fast), neighbours (0 Scope, 1 All
// Particles), radius, three values, population count, population flags, Condition word.
const uint kGridBins=16u;
uint gridKeys(){return 64u;}
uint gridFirst(){return 64u+p.slots.z;}
uint gridSecond(){return 64u+2u*p.slots.z;}
uint gridHistograms(){return 64u+3u*p.slots.z;}
uint gridStarts(){return gridHistograms()+16u*((p.slots.z+255u)/256u);}
uint gridEnds(){return gridStarts()+(1u<<p.ids.y);}
uint gridBodies(){return gridEnds()+(1u<<p.ids.y);}
uint gridSentinel(){return 1u<<p.ids.y;}
uint gridSorted(){return (p.ids.x&1u)==0u?gridFirst():gridSecond();}
// Cells are as wide as the largest Radius of the tick, so a particle's neighbours lie in
// the 27 cells around its own.
float gridCellSize(uint tick){
  float size=0;
  for(uint o=table[tickMeta(tick)+33];o<table[tickMeta(tick)+34];o+=table[o])size=max(size,uintBitsToFloat(table[o+4]));
  return size;
}
ivec3 gridCell(vec3 world,float size){return ivec3(floor(world/size));}
uint gridBucket(ivec3 cell){
  uint n=uint(cell.x)*73856093u^uint(cell.y)*19349663u^uint(cell.z)*83492791u;
  n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;
  return n&(gridSentinel()-1u);
}
