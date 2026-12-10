// Kill operators (particles-3d.md 7.4) follow each tick's Speed records; metadata word 30
// is the first record and word 31 (the first Spin/Align record) ends them. Words: stride, mode (Age,
// Speed, Region, Collisions, Field), two values, population count, region shape (Field: its Condition
// lane bit), side, radius, half extent xyz, Field draw salt; Region adds the start and end from-world poses (collide.glsl); population
// flags and the Condition word close the record.
bool insideRegion(uint shape,vec3 q,vec3 h,float r) {return shape==0u?q.y>=0:insideSolid(shape,q,h,r);}
// One particle's step in its simulation frame: frees its slot (flags 0) when any Kill
// operator of its population removes it. `before` is its position at the step start.
void killStep(uint tick,vec3 before,vec3 position,vec3 velocity,float birth,inout uint flags) {
  uint first=table[tickMeta(tick)+30],end=table[tickMeta(tick)+31],population=(flags>>2)&0x1fffffu;
  if(first==end || flags==0u)return;
  for(uint o=first;o<end;o+=table[o]) {
    uint count=table[o+4];
    if(count!=0 && (population>=count || cf(o+table[o]-1-count+population)==0) || !gate(o))continue;
    uint mode=table[o+1];float a=cf(o+2);
    if(mode==0u) {if(tickValue(tick,1)-birth>=a){flags=0u;return;}continue;}
    if(mode==3u) {if(float((flags>>23)&127u)>=a){flags=0u;return;}continue;}
    // Field: field.comp already drew this particle's death from its Field value.
    if(mode==4u) {if(((conditionFields>>table[o+5])&1u)!=0u){flags=0u;return;}continue;}
    if(mode==1u) {
      float speed=length(worldVector(tick,velocity));
      if(speed<a || speed>cf(o+3)){flags=0u;return;}
      continue;
    }
    // Region: the step start through the start pose and its end through the end pose, so a
    // particle crossing a thin or moving region inside one step is still removed.
    uint shape=table[o+5];vec3 h=vec3(cf(o+8),cf(o+9),cf(o+10)),n;float r=cf(o+7);
    vec3 s=cmap(o+12,worldPoint(tick,before),1),e=cmap(o+24,worldPoint(tick,position),1);
    bool inside=insideRegion(shape,e,h,r);
    if(table[o+6]==1u)inside=inside || insideRegion(shape,s,h,r) || (shape!=0u && enterSolid(shape,s,e-s,h,r,n)>=0);
    else inside=!inside;
    if(inside){flags=0u;return;}
  }
}
