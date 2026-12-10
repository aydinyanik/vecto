// Compact authored transform operations; evaluated once at each actual birth.
// `rate` receives the transform's derivative per second within a segment (product rule
// over the operations), so rate*point is the birth point's velocity.
float birthWord(uint offset) {return uintBitsToFloat(table[offset]);}
mat4 birthSegment(uint selected,float birth,out mat4 rate) {
  float a=birthWord(selected),b=birthWord(selected+1);
  float t=b>a?clamp((birth-a)/(b-a),0,1):0,perSecond=b>a?1/(b-a):0;
  mat4 result=mat4(1);rate=mat4(0);uint operations=table[selected+2],offset=selected+3;
  for(uint i=0;i<operations;++i,offset+=25) {
    uint kind=table[offset];mat4 value=mat4(1),slope=mat4(0);
    if(kind==0) {
      for(uint r=0;r<3;++r)for(uint c=0;c<4;++c) {
        float first=birthWord(offset+1+r*4+c),last=birthWord(offset+13+r*4+c);
        value[c][r]=mix(first,last,t);slope[c][r]=last-first;
      }
    } else {
      vec3 v,dv;
      for(uint j=0;j<3;++j){float first=birthWord(offset+1+j),last=birthWord(offset+13+j);v[j]=mix(first,last,t);dv[j]=last-first;}
      if(kind==1){value[3]=vec4(v,1);slope[3]=vec4(dv,0);}
      if(kind==3){value[0][0]=v.x;value[1][1]=v.y;value[2][2]=v.z;slope[0][0]=dv.x;slope[1][1]=dv.y;slope[2][2]=dv.z;}
      if(kind==2) {
        vec3 c=cos(radians(v)),s=sin(radians(v)),w=radians(dv);
        mat3 rx=mat3(1,0,0,0,c.x,s.x,0,-s.x,c.x);
        mat3 ry=mat3(c.y,0,-s.y,0,1,0,s.y,0,c.y);
        mat3 rz=mat3(c.z,s.z,0,-s.z,c.z,0,0,0,1);
        mat3 drx=mat3(0,0,0,0,-s.x,c.x,0,-c.x,-s.x)*w.x;
        mat3 dry=mat3(-s.y,0,-c.y,0,0,0,c.y,0,-s.y)*w.y;
        mat3 drz=mat3(-s.z,c.z,0,-c.z,-s.z,0,0,0,0)*w.z;
        value=mat4(rz*ry*rx);slope=mat4(drz*ry*rx+rz*dry*rx+rz*ry*drx);slope[3][3]=0;
      }
    }
    rate=rate*value+result*slope;result*=value;
  }
  rate*=perSecond;
  return result;
}
mat4 birthTransform(float birth,out mat4 rate) {
  uint count=table[p.capacity.z],offset=p.capacity.z+1,selected=offset,moving=offset;
  for(uint i=0;i<count;++i) {
    if(birthWord(offset)<=birth) {
      selected=offset;
      if(birthWord(offset+1)>birthWord(offset))moving=offset;
    }
    offset+=3+25*table[offset+2];
  }
  mat4 result=birthSegment(selected,birth,rate);
  // A tick-end birth selects the zero-length exact-key record; its velocity is the end
  // derivative of the segment it closes, carried into the record's frame (they differ
  // when Local space prefixes that segment with the tick-start system frame).
  if(moving!=selected) {
    mat4 closingRate,closing=birthSegment(moving,birth,closingRate);
    rate=abs(determinant(mat3(closing)))>1e-12?result*inverse(closing)*closingRate:closingRate;
  }
  return result;
}
