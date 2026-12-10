// Trail objects (particles-3d.md 8.8). A Trail draws a ribbon through each member's recent
// positions (trails.comp): the particle itself (point 0), then its newest records, cut at
// Length seconds before the frame. Segment k joins points k and k+1. Neighbouring segments
// split the pixels between them at the bisector of their joint, so translucent and Add
// ribbons show no beads or seams. Segment tile pairs carry the live rank in the low 24 bits
// and the segment's number among all Trails of the particle plus one in the top byte.
// The includer declares `channels`, `table`, `work`, `live`, `batches`, `prefix`, the
// trail history buffer `trails`, the push block `p`, and channel(), row(), passState(),
// visibilityWeight(), hueShift() (appearance.glsl), cardSlab() (card.glsl) and capsuleTiles().
const uint kTrailWords=16u,kTrailSamples=64u,kTrailSegments=254u;
// Look word 2069 holds the render section (particles_3d_trails.hpp).
uint trailSection(){return table[table[p.ids.w]+40u+2069u];}
uint trailRecord(uint t){uint s=trailSection();return s+4u+t*(kTrailWords+table[s+1u]+6u*kTrailSamples);}
float trailValue(uint o){return uintBitsToFloat(table[o]);}
// The particle's part in its trails this pass: projection, head and the colour it lends.
struct TrailSource {
  vec4 rows[4];vec3 head,tint;
  uint population,appearance,layer;
  uint space; // Kaleidoscope copy words (kaleidoscope.glsl); 0: this copy draws nothing.
  float scale;bool living;
};
// `handle` names a particle slot or one of its Kaleidoscope copies (kaleidoscope.glsl): a copy's
// rows draw its trail and lines reflected or turned, from the source particle's history.
TrailSource trailSource(uint handle){
  TrailSource s;
  uint source=handleSlot(handle),flags=channels[10u*p.ids.x+source];
  float life=channel(7,source),age=passState(source,s.head,s.rows);
  s.space=kaleidoHandleSpace(handle,flags);kaleidoRows(s.space,s.rows);
  s.living=(flags&2u)!=0u && age>=0 && age<life;
  // A dead particle's trail stays where it died while it shrinks.
  if(!s.living)s.head=vec3(channel(0,source),channel(1,source),channel(2,source));
  s.population=(flags>>2u)&0x1fffffu;
  s.appearance=table[p.ids.w]+40u+s.population*2072u;
  float lifeIndex=clamp(age/max(life,1e-10),0,1)*255;uint lower=min(uint(lifeIndex),254u),lifeRow=s.appearance+8u+lower*8u;
  vec4 lifeColor=mix(row(lifeRow+4u),row(lifeRow+12u),lifeIndex-float(lower));
  s.tint=hueShift(s.appearance,source,baseColor(s.appearance,source)*lifeColor.rgb);
  // A Material (shader-graph.md 5.8): the trail takes the particle's color, unlit.
  uint material=particleMaterialRecord(s.appearance);
  if(material!=0u){
    ParticleShade shade=particleShade(material,SG_SEGMENT_PARTICLE,s.head,(flags&1u)!=0u,
        vec3(channel(3,source),channel(4,source),channel(5,source)),age,life,
        channels[8u*p.ids.x+source],channels[9u*p.ids.x+source]);
    s.tint=shade.base+shade.emission;
  }
  float depth=dot(s.rows[3],vec4(s.head,1));
  s.layer=40u;while(s.layer+16u<40u+16u*work[32] && depth>=uintBitsToFloat(work[s.layer+1u]))s.layer+=16u;
  s.scale=uintBitsToFloat(work[s.layer+2u]);
  return s;
}
// One Trail's history of `source`: false when the particle is not a member, has no record
// yet or its trail has shrunk away.
struct TrailState {uint o,row,ring,count,drawn;float span,cutoff,head;};
bool trailState(uint t,uint source,TrailSource s,out TrailState state){
  uint o=trailRecord(t),groups=table[trailSection()+1u],slots=p.ids.y;
  state.o=o;state.drawn=0u;
  if(source>=slots || (table[o+9u]!=0u && (s.population>=groups || trailValue(o+kTrailWords+s.population)==0)))return false;
  state.row=table[o];state.ring=table[o+1u];state.count=trails[state.row*slots+source];
  if(state.count==0u || uintBitsToFloat(trails[(state.row+1u)*slots+source])!=channel(6,source))return false;
  state.span=trailValue(o+3u);state.cutoff=p.emission.x-state.span;
  state.head=s.living?p.emission.x:uintBitsToFloat(trails[(state.row+2u)*slots+source]);
  state.drawn=min(min(state.count,state.ring),table[o+2u]);
  return state.span>0 && state.head>state.cutoff;
}
// Record k of the history, newest first: xyz and the time it was recorded.
vec4 trailSample(TrailState state,uint source,uint k){
  uint at=(state.row+3u)*p.ids.y+4u*(((state.count-1u-k)%state.ring)*p.ids.y+source);
  return uintBitsToFloat(uvec4(trails[at],trails[at+1u],trails[at+2u],trails[at+3u]));
}
// Point j of the drawn trail: the particle, then records not older than the cutoff, then
// one point interpolated at the cutoff.
bool trailPoint(TrailState state,TrailSource s,uint source,uint j,out vec4 point){
  point=vec4(s.head,state.head);
  if(j==0u)return true;
  if(j>state.drawn)return false;
  vec4 record=trailSample(state,source,j-1u);
  if(record.w>=state.cutoff){point=record;return true;}
  vec4 previous=j==1u?vec4(s.head,state.head):trailSample(state,source,j-2u);
  if(!(previous.w>state.cutoff))return false;
  point=mix(previous,record,(previous.w-state.cutoff)/max(previous.w-record.w,1e-30));
  return true;
}
// Connect lines (connect.glsl) share the segment numbering, after the Trail segments.
struct TrailSegment {vec2 a,b,ta,tb;float ra,rb,sigma,za,zb;vec4 ea,eb;};
uint connectCount();
uint connectTiles(uint source,uint index,uint offset,TrailSource s,inout uint numbered,uint total);
bool connectDecode(uint source,TrailSource s,uint numbered,out TrailSegment g,out bool normal);
// Layer pixels and camera depth; false behind the camera.
bool trailProject(TrailSource s,vec3 position,out vec3 projected){
  vec4 point=vec4(position,1);float w=dot(s.rows[2],point);
  projected=vec3((vec2(dot(s.rows[0],point),dot(s.rows[1],point))/w+1)*.5*vec2(p.extent.xy)*s.scale,dot(s.rows[3],point));
  return w>0 && !any(isnan(projected)) && !any(isinf(projected));
}
// Width and opacity multipliers and linear RGBA at `u` along the trail (0 the particle).
void trailAlong(uint o,float u,out vec2 shape,out vec4 color){
  float x=clamp(u,0,1)*float(kTrailSamples-1u);uint lower=min(uint(x),kTrailSamples-2u);float f=x-float(lower);
  uint a=o+kTrailWords+table[trailSection()+1u]+6u*lower,b=a+6u;
  shape=mix(vec2(trailValue(a),trailValue(a+1u)),vec2(trailValue(b),trailValue(b+1u)),f);
  color=mix(row(a+2u),row(b+2u),f);
}
// A segment in layer pixels: ends, the joint bisectors that bound it, radii, depth of field
// sigma and, when `shade`, premultiplied emission at both ends.
float trailSigma(float depth){
  return uintBitsToFloat(work[34])*abs(depth-uintBitsToFloat(work[33]))/(work[35]!=0u?max(depth,1e-30):1)/sqrt(8.);
}
bool trailSegment(TrailState state,TrailSource s,uint source,uint k,bool shade,out TrailSegment g){
  g.ea=vec4(0);g.eb=vec4(0);g.ta=vec2(0);g.tb=vec2(0);g.a=vec2(0);g.b=vec2(0);g.ra=0;g.rb=0;g.sigma=0;g.za=0;g.zb=0;
  vec4 pa,pb,pn;vec3 a,b,n;
  // A Kaleidoscope copy draws the part of the segment inside its source region; a cut end
  // has no joint with the neighbouring segment.
  bool cutA=false,cutB=false;
  if(!trailPoint(state,s,source,k,pa) || !trailPoint(state,s,source,k+1u,pb) ||
      !kaleidoClip(s.space,pa,pb,cutA,cutB) ||
      !trailProject(s,pa.xyz,a) || !trailProject(s,pb.xyz,b))return false;
  if(min(a.z,b.z)<p.clip.x || max(a.z,b.z)>p.clip.y)return false;
  precise vec2 d=b.xy-a.xy;float len=length(d);if(!(len>=1e-3))return false;
  precise vec2 u=d/len;g.a=a.xy;g.b=b.xy;g.ta=u;g.tb=u;g.za=a.z;g.zb=b.z;
  // Both segments at a joint compute its bisector from the same two directions.
  if(!cutA && k>0u && trailPoint(state,s,source,k-1u,pn) && trailProject(s,pn.xyz,n)){
    precise vec2 e=a.xy-n.xy;float l=length(e);
    if(l>=1e-3){precise vec2 m=e/l+u;if(length(m)>1e-4)g.ta=normalize(m);}
  }
  if(!cutB && trailPoint(state,s,source,k+2u,pn) && trailProject(s,pn.xyz,n)){
    precise vec2 e=n.xy-b.xy;float l=length(e);
    if(l>=1e-3){precise vec2 m=u+e/l;if(length(m)>1e-4)g.tb=normalize(m);}
  }
  float ua=(p.emission.x-pa.w)/state.span,ub=(p.emission.x-pb.w)/state.span;
  vec2 sa,sb;vec4 ca,cb;trailAlong(state.o,ua,sa,ca);trailAlong(state.o,ub,sb,cb);
  float width=.5*trailValue(state.o+4u)*sqrt(p.look.x*p.look.y)*s.scale;
  g.ra=width*max(sa.x,0);g.rb=width*max(sb.x,0);g.sigma=.5*(trailSigma(a.z)+trailSigma(b.z))*s.scale;
  if(!(max(g.ra,g.rb)>0))return false;
  if(!shade)return true;
  float opacity=trailValue(state.o+5u),intensity=trailValue(state.o+6u);
  vec3 tint=table[state.o+8u]==0u?s.tint:vec3(1);
  float alphaA=clamp(opacity*sa.y*ca.a,0,1)*visibilityWeight(s.appearance,a.z);
  float alphaB=clamp(opacity*sb.y*cb.a,0,1)*visibilityWeight(s.appearance,b.z);
  g.ea=vec4(depthFog(tint*ca.rgb*intensity*alphaA,alphaA,a.z),alphaA);g.eb=vec4(depthFog(tint*cb.rgb*intensity*alphaB,alphaB,b.z),alphaB);
  return true;
}
// Reach of trailCoverage around the segment: its radius plus the soft ends' Gaussian tails
// (2.2 erf scales across and past a joint, about 3.1 sigma each way) and the pixel filter.
float trailSupport(TrailSegment g){return 2*max(g.ra,g.rb)+2+4.6*g.sigma;}
// Tile pairs of every trail segment of `handle` (live rank `index`; a slot or a Kaleidoscope
// copy). Counts when `offset` is ~0u, raising the early-out ratio for Normal Trails; otherwise
// writes them from `offset`.
uint trailTiles(uint handle,uint index,uint offset){
  uint count=table[trailSection()],total=0u,numbered=0u,source=handleSlot(handle);
  if((count==0u && connectCount()==0u) || p.look.w!=0)return 0u;
  TrailSource s=trailSource(handle);
  if(s.space==0u)return 0u;
  for(uint t=0u;t<count && numbered<kTrailSegments;++t){
    TrailState state;if(!trailState(t,source,s,state))continue;
    bool drew=false;
    for(uint k=0u;k<state.drawn && numbered<kTrailSegments;++k,++numbered){
      TrailSegment g;if(!trailSegment(state,s,source,k,false,g))continue;
      uint n=capsuleTiles(g.a,g.b-g.a,trailSupport(g),s.layer,0xffffffffu,offset==0xffffffffu?offset:offset+total,index|((numbered+1u)<<24u));
      total+=n;drew=drew || n>0u;
    }
    if(drew && offset==0xffffffffu){
      float peak=trailValue(state.o+10u)*(table[state.o+8u]==0u?max(s.tint.r,max(s.tint.g,s.tint.b)):1);
      atomicMax(prefix[256],floatBitsToUint(table[state.o+7u]==0u?peak:uintBitsToFloat(0x7f800000u)));
    }
  }
  return total+connectTiles(source,index,offset,s,numbered,total);
}
// The segment a trail tile pair names, for rasterization.
bool trailDecode(uint pair,out TrailSegment g,out bool normal){
  uint index=pair&0xffffffu,numbered=(pair>>24u)-1u,count=table[trailSection()];
  uint handle=live[4u+(batches[0]+255u)/256u+index],source=handleSlot(handle);
  TrailSource s=trailSource(handle);normal=false;
  for(uint t=0u;t<count;++t){
    TrailState state;if(!trailState(t,source,s,state))continue;
    if(numbered<state.drawn){normal=table[state.o+7u]==0u;return trailSegment(state,s,source,numbered,true,g);}
    numbered-=state.drawn;
  }
  return connectDecode(source,s,numbered,g,normal);
}
// Staged trail record (tiles.comp kRecordWords): a, blend, type 7, radii, sigma, emission
// at a, emission at b, b, no motion delta, then both bisectors.
void trailStage(uint pair,uint r){
  TrailSegment g;bool normal;
  if(!trailDecode(pair,g,normal)){g.ra=0;g.rb=0;}
  prefix[r]=floatBitsToUint(g.a.x);prefix[r+1u]=floatBitsToUint(g.a.y);prefix[r+2u]=0u;prefix[r+3u]=floatBitsToUint(normal?1.:0.);
  prefix[r+4u]=floatBitsToUint(7.);prefix[r+5u]=floatBitsToUint(g.ra);prefix[r+6u]=floatBitsToUint(g.rb);prefix[r+7u]=floatBitsToUint(g.sigma);
  for(uint k=0u;k<4u;++k){prefix[r+8u+k]=floatBitsToUint(g.ea[k]);prefix[r+12u+k]=floatBitsToUint(g.eb[k]);}
  prefix[r+16u]=floatBitsToUint(g.b.x);prefix[r+17u]=floatBitsToUint(g.b.y);prefix[r+18u]=0u;prefix[r+19u]=0u;
  prefix[r+20u]=floatBitsToUint(g.ta.x);prefix[r+21u]=floatBitsToUint(g.ta.y);
  prefix[r+22u]=floatBitsToUint(g.tb.x);prefix[r+23u]=floatBitsToUint(g.tb.y);
  // End depths: a split plan compares the depth interpolated along the segment.
  prefix[r+24u]=floatBitsToUint(g.za);prefix[r+25u]=floatBitsToUint(g.zb);
}
// Coverage of a staged segment at pixel centre `at`: the bisectors give each pixel to one
// segment; across the segment a slab of the interpolated radius, filtered by the pixel and
// depth of field like a Card edge (cardSlab).
float trailCoverage(vec2 at,uint r,out vec4 emission,out float along){
  emission=vec4(0);along=0;
  vec2 a=uintBitsToFloat(uvec2(prefix[r],prefix[r+1u])),b=uintBitsToFloat(uvec2(prefix[r+16u],prefix[r+17u]));
  vec2 ta=uintBitsToFloat(uvec2(prefix[r+20u],prefix[r+21u])),tb=uintBitsToFloat(uvec2(prefix[r+22u],prefix[r+23u]));
  float ra=uintBitsToFloat(prefix[r+5u]),rb=uintBitsToFloat(prefix[r+6u]),sigma=uintBitsToFloat(prefix[r+7u]);
  // Under depth of field the joint bisectors and the miter limit are blurred edges of the
  // ribbon too (e: erf scale of the lens Gaussian). Segments sharing a joint share its
  // bisector, so their two soft edges still sum to one: no seam and no hard shards through a
  // defocused trail. In focus they stay the exact cuts they were.
  float s=sqrt(2*(sigma*sigma+1./12.)),e=1.41421356*sigma,fade=2.2*e;
  float startSide=dot(at-a,ta),endSide=dot(at-b,tb);
  if(!(max(ra,rb)>0) || startSide<-fade || endSide>fade)return 0;
  vec2 d=b-a,q=at-a;float len2=dot(d,d),u=clamp(dot(q,d)/len2,0,1);along=u;
  // Miter limit: past a joint the ribbon reaches at most its radius there, so a sharp turn
  // ends flat instead of in a long spike (a right angle keeps its full corner).
  float reach=dot(q,d)/sqrt(len2),len=sqrt(len2);
  if(reach<-ra-2*fade || reach>len+rb+2*fade)return 0;
  float across=abs(q.x*d.y-q.y*d.x)/len;
  emission=mix(uintBitsToFloat(uvec4(prefix[r+8u],prefix[r+9u],prefix[r+10u],prefix[r+11u])),
      uintBitsToFloat(uvec4(prefix[r+12u],prefix[r+13u],prefix[r+14u],prefix[r+15u])),u);
  float slab=cardSlab(across,mix(ra,rb,u),s);
  if(e<1e-4)return startSide>=0 && endSide<0 && reach>=-ra && reach<=len+rb?slab:0;
  float ends=.25*(1+erfApprox(startSide/e))*(1-erfApprox(endSide/e));
  // The miter edge sits one blur reach further out, so it never dims the shared joint.
  float miter=.25*(1+erfApprox((reach+ra+fade)/e))*(1+erfApprox((len+rb+fade-reach)/e));
  return slab*ends*miter;
}
