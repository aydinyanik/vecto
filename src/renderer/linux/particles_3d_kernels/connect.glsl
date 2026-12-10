// Connect objects (particles-3d.md 8.9): lines between nearby particles, found each pass from
// the drawn positions. Per Connect object, stage 16 clears the hash bucket heads, stage 17
// links every member particle into the bucket of its cell (cells as wide as Connection
// Distance) and stage 18 fills each member's line slots with its nearest neighbours between
// Min Distance and Connection Distance, nearest first, ties broken by particle identity. A line
// is drawn only when both ends picked each other (strict limit), from the end with the lower
// identity, as a trail segment numbered after the particle's Trail segments.
// The includer declares the Connect buffer `connect` (binding 14) and includes trail.glsl.
// Buffer words (particles_3d_tiles.hpp TilePlan::connect_bytes): word 0 counts particles whose
// search reached kConnectVisits, then the bucket heads, then per source its list link, its
// position and space flag, and its line slots (the partner's source, ~0 for none).
const uint kConnectWords=16u,kConnectVisits=1024u,kConnectNone=0xffffffffu;
uint connectSection(){return table[trailSection()+2u];}
uint connectCount(){return table[connectSection()];}
uint connectRecord(uint c){uint s=connectSection();return s+4u+c*(kConnectWords+table[s+1u]);}
float connectValue(uint o){return uintBitsToFloat(table[o]);}
// Particle slots: the line search runs per particle, not per Kaleidoscope copy (8.10).
uint connectSources(){return p.ids.x;}
uint connectBuckets(){uint n=min(connectSources(),1u<<24u);return n<=256u?256u:1u<<uint(findMSB(n-1u)+1);}
uint connectNext(){return 4u+connectBuckets();}
uint connectBodies(){return connectNext()+connectSources();}
uint connectSlot(uint c,uint k,uint source){
  return connectBodies()+4u*connectSources()+(table[connectRecord(c)+15u]+k)*connectSources()+source;
}
// Whether `source` takes part in Connect `c` this pass: alive and in its scope. `position` is
// the drawn position in the particle's own space (World or Local, `local`).
bool connectMember(uint c,uint source,out vec3 position,out bool local){
  uint o=connectRecord(c),flags=channels[10u*p.ids.x+source],population=(flags>>2u)&0x1fffffu;
  vec4 rows[4];float age=passState(source,position,rows);local=(flags&1u)!=0u;
  if((flags&2u)==0u || !(age>=0) || !(age<channel(7,source)))return false;
  uint groups=table[connectSection()+1u];
  return table[o+14u]==0u || (population<groups && connectValue(o+kConnectWords+population)!=0);
}
ivec3 connectCell(vec3 position,float size){return ivec3(floor(position/size));}
uint connectBucket(ivec3 cell){
  uint n=uint(cell.x)*73856093u^uint(cell.y)*19349663u^uint(cell.z)*83492791u;
  n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;
  return n&(connectBuckets()-1u);
}
// Strict order of candidates: nearer first, then lower identity.
bool connectBefore(float d,uvec2 id,float other,uvec2 otherId){
  return d<other || (d==other && (id.x<otherId.x || (id.x==otherId.x && id.y<otherId.y)));
}
uvec2 connectIdentity(uint source){return uvec2(channels[8u*p.ids.x+source],channels[9u*p.ids.x+source]);}
// Stages 16-18 of Connect `p.ids.z` (tiles.comp).
void connectStage(uint stage,uint i,uint count,uint rankBase){
  uint c=p.ids.z,o=connectRecord(c),maximum=table[o];
  if(stage==16u){if(i<connectBuckets())connect[4u+i]=kConnectNone;return;}
  if(i>=count)return;
  // The search runs once per particle: on its plain handle, not on Kaleidoscope copies (8.10).
  uint source=live[rankBase+i];
  if(handleCopy(source)!=0u || source>=connectSources())return;
  vec3 position;bool local;
  bool member=connectMember(c,source,position,local);
  float size=connectValue(o+1u);
  if(stage==17u){
    if(!member){for(uint k=0u;k<maximum;++k)connect[connectSlot(c,k,source)]=kConnectNone;return;}
    uint body=connectBodies()+4u*source;
    connect[body]=floatBitsToUint(position.x);connect[body+1u]=floatBitsToUint(position.y);
    connect[body+2u]=floatBitsToUint(position.z);connect[body+3u]=local?1u:0u;
    connect[connectNext()+source]=atomicExchange(connect[4u+connectBucket(connectCell(position,size))],source);
    return;
  }
  if(!member)return;
  float far=size*size,near=connectValue(o+2u)*connectValue(o+2u);
  float best[16];uint chosen[16];uvec2 ids[16];uint found=0u,visits=0u;
  ivec3 home=connectCell(position,size);
  for(int z=-1;z<=1;++z)for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
    ivec3 cell=home+ivec3(x,y,z);
    for(uint j=connect[4u+connectBucket(cell)];j!=kConnectNone && visits<kConnectVisits;j=connect[connectNext()+j]){
      ++visits;
      if(j==source)continue;
      uint body=connectBodies()+4u*j;
      vec3 other=uintBitsToFloat(uvec3(connect[body],connect[body+1u],connect[body+2u]));
      // Another cell sharing this bucket is visited from its own cell; mixed spaces never connect.
      if(connectCell(other,size)!=cell || (connect[body+3u]!=0u)!=local)continue;
      vec3 d=other-position;float d2=dot(d,d);
      if(!(d2<=far) || d2<near)continue;
      uvec2 id=connectIdentity(j);
      if(found==maximum && !connectBefore(d2,id,best[found-1u],ids[found-1u]))continue;
      uint at=min(found,maximum-1u);
      while(at>0u && connectBefore(d2,id,best[at-1u],ids[at-1u])){
        best[at]=best[at-1u];chosen[at]=chosen[at-1u];ids[at]=ids[at-1u];--at;
      }
      best[at]=d2;chosen[at]=j;ids[at]=id;found=min(found+1u,maximum);
    }
  }
  if(visits>=kConnectVisits)atomicAdd(connect[0],1u);
  for(uint k=0u;k<maximum;++k)connect[connectSlot(c,k,source)]=k<found?chosen[k]:kConnectNone;
}
// The partner of line slot k of Connect `c` for `source`, when the line is drawn from it:
// both picked each other and `source` has the lower identity.
bool connectPartner(uint c,uint k,uint source,out uint partner){
  partner=connect[connectSlot(c,k,source)];
  if(partner==kConnectNone || partner>=connectSources())return false;
  uvec2 a=connectIdentity(source),b=connectIdentity(partner);
  if(!(a.x<b.x || (a.x==b.x && a.y<b.y)))return false;
  uint maximum=table[connectRecord(c)];
  for(uint m=0u;m<maximum;++m)if(connect[connectSlot(c,m,partner)]==source)return true;
  return false;
}
// The drawn opacity of a particle: its look Opacity, Opacity Variation and Opacity and Color
// alpha over Life, so a line fades with the particles at its ends.
float connectEndAlpha(TrailSource s,uint source){
  float life=channel(7,source),age=p.emission.x-channel(6,source);
  float lifeIndex=clamp(age/max(life,1e-10),0,1)*255;uint lower=min(uint(lifeIndex),254u),lifeRow=s.appearance+8u+lower*8u;
  float f=lifeIndex-float(lower);
  float opacity=mix(uintBitsToFloat(table[lifeRow+1u]),uintBitsToFloat(table[lifeRow+9u]),f)*mix(row(lifeRow+4u).a,row(lifeRow+12u).a,f);
  return clamp(uintBitsToFloat(table[s.appearance+2u])*opacityScale(s.appearance,source)*opacity,0,1);
}
vec3 connectProject(vec4 rows[4],float scale,vec3 position,out bool visible){
  vec4 point=vec4(position,1);float w=dot(rows[2],point);
  vec3 projected=vec3((vec2(dot(rows[0],point),dot(rows[1],point))/w+1)*.5*vec2(p.extent.xy)*scale,dot(rows[3],point));
  visible=w>0 && !any(isnan(projected)) && !any(isinf(projected));
  return projected;
}
// The line of slot k of Connect `c` from `source` as a trail segment with butt ends at both
// particles; false when no line is drawn from this slot.
bool connectSegment(uint c,uint k,uint source,TrailSource s,bool shade,out TrailSegment g,out bool normal){
  g.ea=vec4(0);g.eb=vec4(0);g.ta=vec2(0);g.tb=vec2(0);g.a=vec2(0);g.b=vec2(0);g.ra=0;g.rb=0;g.sigma=0;g.za=0;g.zb=0;
  uint o=connectRecord(c),partner;normal=table[o+6u]==0u;
  if(!s.living || !connectPartner(c,k,source,partner))return false;
  vec3 far;vec4 farRows[4];passState(partner,far,farRows);
  // A Kaleidoscope copy (8.10) draws the part of the line inside its source region.
  kaleidoRows(s.space,farRows);
  vec4 near=vec4(s.head,0),end=vec4(far,0);bool cutNear,cutEnd;
  if(!kaleidoClip(s.space,near,end,cutNear,cutEnd))return false;
  bool va,vb;vec3 a=connectProject(s.rows,s.scale,near.xyz,va),b=connectProject(farRows,s.scale,end.xyz,vb);
  if(!va || !vb || min(a.z,b.z)<p.clip.x || max(a.z,b.z)>p.clip.y)return false;
  precise vec2 d=b.xy-a.xy;float len=length(d);if(!(len>=1e-3))return false;
  g.a=a.xy;g.b=b.xy;g.ta=d/len;g.tb=g.ta;g.za=a.z;g.zb=b.z;
  float width=.5*connectValue(o+3u)*sqrt(p.look.x*p.look.y)*s.scale;
  g.ra=width;g.rb=width;g.sigma=.5*(trailSigma(a.z)+trailSigma(b.z))*s.scale;
  if(!(width>0))return false;
  if(!shade)return true;
  // Distance Fade: from Fade Start to Connection Distance, measured between the particles.
  float fade=1;
  if(table[o+12u]!=0u){
    float distance=connectValue(o+1u),start=min(connectValue(o+13u),distance);
    fade=start<distance?1-smoothstep(start,distance,length(far-s.head)):1;
  }
  TrailSource t=trailSource(partner);
  float opacity=connectValue(o+4u)*fade,intensity=connectValue(o+5u);
  bool custom=table[o+7u]!=0u;vec4 color=row(o+8u);
  vec3 ca=custom?color.rgb:s.tint,cb=custom?color.rgb:t.tint;
  if(custom)opacity*=color.a;
  float alphaA=clamp(opacity*connectEndAlpha(s,source),0,1)*visibilityWeight(s.appearance,a.z);
  float alphaB=clamp(opacity*connectEndAlpha(t,partner),0,1)*visibilityWeight(t.appearance,b.z);
  g.ea=vec4(depthFog(ca*intensity*alphaA,alphaA,a.z),alphaA);g.eb=vec4(depthFog(cb*intensity*alphaB,alphaB,b.z),alphaB);
  return true;
}
// Tile pairs of the lines drawn from `source`, numbered from `numbered`; counts when `offset`
// is ~0u (raising the early-out ratio for Normal lines), otherwise writes them.
uint connectTiles(uint source,uint index,uint offset,TrailSource s,inout uint numbered,uint total){
  uint written=0u,count=connectCount();
  for(uint c=0u;c<count && numbered<kTrailSegments;++c){
    uint o=connectRecord(c),maximum=table[o];
    for(uint k=0u;k<maximum && numbered<kTrailSegments;++k,++numbered){
      TrailSegment g;bool normal;
      if(!connectSegment(c,k,source,s,false,g,normal))continue;
      uint n=capsuleTiles(g.a,g.b-g.a,trailSupport(g),s.layer,0xffffffffu,
          offset==0xffffffffu?offset:offset+total+written,index|((numbered+1u)<<24u));
      written+=n;
      if(n>0u && offset==0xffffffffu){
        float peak;
        if(table[o+7u]!=0u)peak=max(connectValue(o+8u),max(connectValue(o+9u),connectValue(o+10u)));
        else {
          vec3 far=trailSource(connect[connectSlot(c,k,source)]).tint;
          peak=max(max(s.tint.r,max(s.tint.g,s.tint.b)),max(far.r,max(far.g,far.b)));
        }
        peak*=connectValue(o+5u);
        atomicMax(prefix[256],floatBitsToUint(normal?peak:uintBitsToFloat(0x7f800000u)));
      }
    }
  }
  return written;
}
// The line a tile pair names, `numbered` counted past the particle's Trail segments.
bool connectDecode(uint source,TrailSource s,uint numbered,out TrailSegment g,out bool normal){
  normal=false;
  uint count=connectCount();
  for(uint c=0u;c<count;++c){
    uint maximum=table[connectRecord(c)];
    if(numbered<maximum)return connectSegment(c,numbered,source,s,true,g,normal);
    numbered-=maximum;
  }
  return false;
}
