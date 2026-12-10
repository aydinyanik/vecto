// Change Group operators (particles-3d.md 4.3) follow each tick's Repel/Flock records;
// metadata word 34 is the first record and word 35 ends them. Words: stride, population
// count, destination population per population (UINT32_MAX: unchanged), Condition word.
// Applied after the Kill operators, in hierarchy order, so one step can chain them.
void changeStep(uint tick,inout uint flags) {
  uint first=table[tickMeta(tick)+34],end=table[tickMeta(tick)+35];
  if(first==end || flags==0u)return;
  for(uint o=first;o<end;o+=table[o]) {
    uint population=(flags>>2)&0x1fffffu;
    if(population>=table[o+1])continue;
    uint target=table[o+2u+population];
    if(target==0xffffffffu || !gate(o))continue;
    flags=(flags&0xff800003u)|(target<<2); // Keeps everything but the population.
  }
}
