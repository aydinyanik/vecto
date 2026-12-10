// Closest-point search over a Particle3DPath table (particles-3d.md 7.4, 7.5), shared by Follow
// Path and Path Fields. The includer declares `table`.
vec3 pathVector(uint o) {return vec3(uintBitsToFloat(table[o]),uintBitsToFloat(table[o+1]),uintBitsToFloat(table[o+2]));}
float boxNear(uint o,vec3 q) {vec3 d=max(max(pathVector(o)-q,q-pathVector(o+3)),vec3(0));return dot(d,d);}
// Farthest corner: the box is tight around its segments, so one lies at least this close.
float boxFar(uint o,vec3 q) {vec3 d=max(abs(q-pathVector(o)),abs(q-pathVector(o+3)));return dot(d,d);}
float segmentParameter(uint e,vec3 q) {
  vec3 a=pathVector(e),d=pathVector(e+3)-a;float n=dot(d,d);
  return n>0?clamp(dot(q-a,d)/n,0,1):0;
}
float segmentDistance(uint e,vec3 q,float t) {vec3 d=q-mix(pathVector(e),pathVector(e+3),t);return dot(d,d);}
// Closest path segment and parameter to `q` within squared distance `limit` (local units);
// false when none is that close. Each level first takes the smallest farthest-corner bound,
// then descends only into boxes that can beat it.
bool closestOnPath(uint path,vec3 q,float limit,out uint segment,out float parameter) {
  uint g=table[path+1],chunks=table[path+2],tops=table[path+3];
  uint topBase=path+8u,chunkBase=topBase+tops*8u,segmentBase=chunkBase+chunks*8u;
  float bound=limit;
  for(uint t=0;t<tops;++t)bound=min(bound,boxFar(topBase+t*8u,q));
  for(uint t=0;t<tops;++t) {
    uint top=topBase+t*8u;if(boxNear(top,q)>bound)continue;
    for(uint c=table[top+6],last=c+table[top+7];c<last;++c)bound=min(bound,boxFar(chunkBase+c*8u,q));
  }
  float best=bound*1.0001+1e-6;bool found=false;segment=0u;parameter=0;
  for(uint t=0;t<tops;++t) {
    uint top=topBase+t*8u;if(boxNear(top,q)>best)continue;
    for(uint c=table[top+6],last=c+table[top+7];c<last;++c) {
      uint chunk=chunkBase+c*8u;if(boxNear(chunk,q)>best)continue;
      for(uint s=table[chunk+6],end=s+table[chunk+7];s<end;++s) {
        uint e=segmentBase+s*14u;float u=segmentParameter(e,q),d=segmentDistance(e,q,u);
        if(d<best){best=d;segment=s;parameter=u;found=true;}
      }
    }
  }
  return found;
}
// The closest point on the part of the path between arc fractions `low` and `high`, so a trimmed
// end reads as the path's end. The farthest-corner bound does not hold here: a box's nearest
// segment may be trimmed away. `along` is the arc fraction found.
bool closestOnTrimmed(uint path,vec3 q,float limit,float low,float high,out uint segment,out float parameter,out float along) {
  uint tops=table[path+3],chunks=table[path+2],arcs=path+table[path+4];
  uint topBase=path+8u,chunkBase=topBase+tops*8u,segmentBase=chunkBase+chunks*8u;
  float best=limit*1.0001+1e-6;bool found=false;segment=0u;parameter=0;along=0;
  for(uint t=0;t<tops;++t) {
    uint top=topBase+t*8u;if(boxNear(top,q)>best)continue;
    for(uint c=table[top+6],last=c+table[top+7];c<last;++c) {
      uint chunk=chunkBase+c*8u;if(boxNear(chunk,q)>best)continue;
      for(uint s=table[chunk+6],end=s+table[chunk+7];s<end;++s) {
        float from=uintBitsToFloat(table[arcs+s]),to=uintBitsToFloat(table[arcs+s+1u]);
        if(to<low || from>high)continue;
        float span=to-from,first=span>0?max(0,(low-from)/span):0,final_=span>0?min(1,(high-from)/span):1;
        uint e=segmentBase+s*14u;float u=clamp(segmentParameter(e,q),first,final_),d=segmentDistance(e,q,u);
        if(d<best){best=d;segment=s;parameter=u;along=from+span*u;found=true;}
      }
    }
  }
  return found;
}
// Fill-rule containment of the table's contours in their plane, from a ray along +X.
bool insideContours(uint path,vec2 q) {
  uint tops=table[path+3],chunks=table[path+2];bool evenOdd=table[path+5]!=0u;
  uint topBase=path+8u,chunkBase=topBase+tops*8u,segmentBase=chunkBase+chunks*8u;
  int winding=0;uint crossings=0u;
  for(uint t=0;t<tops;++t) {
    uint top=topBase+t*8u;
    if(q.y<uintBitsToFloat(table[top+1]) || q.y>uintBitsToFloat(table[top+4]) || q.x>uintBitsToFloat(table[top+3]))continue;
    for(uint c=table[top+6],last=c+table[top+7];c<last;++c) {
      uint chunk=chunkBase+c*8u;
      if(q.y<uintBitsToFloat(table[chunk+1]) || q.y>uintBitsToFloat(table[chunk+4]) || q.x>uintBitsToFloat(table[chunk+3]))continue;
      for(uint s=table[chunk+6],end=s+table[chunk+7];s<end;++s) {
        uint e=segmentBase+s*14u;vec3 a=pathVector(e),b=pathVector(e+3);
        if((a.y>q.y)==(b.y>q.y) || a.x+(q.y-a.y)/(b.y-a.y)*(b.x-a.x)<=q.x)continue;
        winding+=b.y>a.y?1:-1;++crossings;
      }
    }
  }
  return evenOdd?(crossings&1u)!=0u:winding!=0;
}
