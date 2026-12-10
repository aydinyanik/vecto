// Gaussian Splat captures in the tiled renderer (gaussian-splats.md 5). Splat mode
// (metadata word 51) binds the capture's static records as `channels` (kSplatBaseWords
// words per splat), its SH-rest and spherical-beta words as `trails`, and the frame's
// splat table as `table`:
//   0-15  object-space projection rows x, y, w and camera depth (projection_rows)
//   16    opacity multiplier      17  splat size multiplier
//   18    minimum opacity         19  maximum splat size in object units (0: off)
//   20    crop mode (0 off, 1 keep inside, 2 keep outside; uint)
//   21-23 crop minimum, 24-26 crop maximum (object space)
//   27    SH degree drawn (uint)  28  lobes drawn (uint)
//   29    SH-rest words per splat (uint)  30  lobe base word in `trails` (uint)
//   31    splat count (uint)
//   32-34 camera position in object space   35  orthographic (uint)
//   36-38 camera forward in object space (orthographic view direction)
//   39    screen-space filter variance (px^2): 0.3 classic, 0.1 antialiased
//   40    antialiased opacity compensation (uint)
//   41    convert each splat sRGB -> linear before blending (uint)
//   42    frustum margin (NDC multiple)
//   43    object-to-world scale (largest axis), for Soft Intersection's depth radius
//   44    motion blur (uint): rows at shutter open (48-63) and close (64-79)
//   45    Field targets (uint bits: 1 Opacity, 2 Splat Size, 4 Offset); field.comp wrote each
//         one's per-splat result (property units) to its lane of `live` (section 8)
//   46    layer pixels per metre  47 Offset (metres) without an Offset Field
//   80-91 object space to origin-relative layer space (three rows; Offset length)
//   92-94 Field program offsets in this table (0: none)
//   96    relight (uint; 0 at Light Response 0%, when no word below is read)
//   97    lights (uint, at most 16)   98 Light Response   99 Delight   100 Captured Specular
//   101   normals (uint: 0 Fast, 1 Exact; also moves Offset)   102 Exact normal word in `trails`
//   103   capture is sRGB (uint)      104 median luminance (linear)   105 metres per layer unit
//   106-114 object normal -> layer normal (three rows of the inverse transpose)
//   116+20i light i: centre (origin-relative layer), emission axis, unit u, unit v, half width,
//         half height, flux rgb (W), cos half spread (0 for 180 degrees), sin^2 half spread,
//         area (m^2)
//   436-631 shadows (section 7, GS-005): the light-space opacity grid, splat_shadow_grid.glsl
//   632   reads the 3D Layer's particle shadows (uint; particles-3d.md 8.6, P3D-006 B)
//   633-635 the capture's origin: an origin-relative layer point plus this is particle grid space
//   720-749 the environment light (lighting.glsl environmentIrradiance)
#include "lighting.glsl"
#include "splat_records.glsl"
#include "splat_shadow_grid.glsl"
bool splatMode(){return work[51]!=0u;}
vec4 splatRow(uint k){return uintBitsToFloat(uvec4(table[4u*k],table[4u*k+1u],table[4u*k+2u],table[4u*k+3u]));}
// The output pixel of object point `point` through the four rows at `base` (x, y, w).
vec2 splatScreen(uint base,vec4 point,vec2 size){
  float w=dot(splatRow(base/4u+2u),point);
  return (vec2(dot(splatRow(base/4u),point),dot(splatRow(base/4u+1u),point))/w+1)*.5*size;
}
// Descending camera depth as an unsigned key (sort.comp's depthKey): records sort far to
// near, so the blend's reverse walk is front to back.
uint splatDepthKey(float depth){
  uint bits=floatBitsToUint(depth==0?0:depth);
  return ~(bits^((bits&0x80000000u)!=0u?0xffffffffu:0x80000000u));
}
// Cull order (5.1): Crop, Min Opacity, Max Splat Size, then the view.
bool splatVisible(uint j,out float depth){
  depth=0;
  vec3 c=splatCentre(j);
  uint crop=table[20];
  if(crop!=0u){
    bool inside=all(greaterThanEqual(c,splatTable3(21u))) && all(lessThanEqual(c,splatTable3(24u)));
    if(inside!=(crop==1u))return false;
  }
  float opacity=splatOpacity(j)*splatOpacityScale(j),size=splatSizeScale(j);
  if(opacity<max(splatTable(18u),1./255.) || !(size>0))return false;
  float largest=exp(max(max(splatLogScale(j).x,splatLogScale(j).y),splatLogScale(j).z))*size;
  if(splatTable(19u)>0 && largest>splatTable(19u))return false;
  vec4 point=vec4(splatPlaced(j),1);float w=dot(splatRow(2u),point);depth=dot(splatRow(3u),point);
  if(!(w>0) || depth<p.clip.x || depth>p.clip.y)return false;
  vec2 ndc=vec2(dot(splatRow(0u),point),dot(splatRow(1u),point))/w;
  return all(lessThanEqual(abs(ndc),vec2(splatTable(42u))));
}
// Real spherical harmonics in the 3DGS reference ordering and signs, degrees 1-4.
vec3 splatRest(uint j,uint k){
  uint h=k*3u,base=j*table[29];
  vec3 v;
  for(uint c=0u;c<3u;++c){uint at=h+c;vec2 pair=splatHalves(trails[base+at/2u]);v[c]=(at&1u)!=0u?pair.y:pair.x;}
  return v;
}
vec3 splatColour(uint j,vec3 d){
  uint b=j*kSplatWords;
  vec3 colour=.28209479177387814*vec3(splatHalves(channels[b+7u]),splatHalves(channels[b+8u]).x);
  uint degree=table[27];
  float x=d.x,y=d.y,z=d.z;
  if(degree>=1u)colour+=.4886025119029199*(-y*splatRest(j,0u)+z*splatRest(j,1u)-x*splatRest(j,2u));
  float xx=x*x,yy=y*y,zz=z*z;
  if(degree>=2u){
    colour+=1.0925484305920792*x*y*splatRest(j,3u)-1.0925484305920792*y*z*splatRest(j,4u)+
        .31539156525252005*(2*zz-xx-yy)*splatRest(j,5u)-1.0925484305920792*x*z*splatRest(j,6u)+
        .5462742152960396*(xx-yy)*splatRest(j,7u);
  }
  if(degree>=3u){
    colour+=-.5900435899266435*y*(3*xx-yy)*splatRest(j,8u)+2.890611442640554*x*y*z*splatRest(j,9u)+
        -.4570457994644658*y*(4*zz-xx-yy)*splatRest(j,10u)+.3731763325901154*z*(2*zz-3*xx-3*yy)*splatRest(j,11u)+
        -.4570457994644658*x*(4*zz-xx-yy)*splatRest(j,12u)+1.445305721320277*z*(xx-yy)*splatRest(j,13u)+
        -.5900435899266435*x*(xx-3*yy)*splatRest(j,14u);
  }
  if(degree>=4u){
    colour+=2.5033429417967046*x*y*(xx-yy)*splatRest(j,15u)-1.7701307697799304*y*z*(3*xx-yy)*splatRest(j,16u)+
        .9461746957575601*x*y*(7*zz-1)*splatRest(j,17u)-.6690465435572892*y*z*(7*zz-3)*splatRest(j,18u)+
        .10578554691520431*(zz*(35*zz-30)+3)*splatRest(j,19u)-.6690465435572892*x*z*(7*zz-3)*splatRest(j,20u)+
        .47308734787878004*(xx-yy)*(7*zz-1)*splatRest(j,21u)-1.7701307697799304*x*z*(xx-3*yy)*splatRest(j,22u)+
        .6258357354491761*(xx*(xx-3*yy)-yy*(3*xx-yy))*splatRest(j,23u);
  }
  colour=max(colour+.5,vec3(0));
  // Spherical-beta lobes add light outside the SH clamp (gaussian-splats.md section 10, item 9).
  uint lobes=table[28];
  for(uint l=0u;l<lobes;++l){
    uint o=table[30]+(j*lobes+l)*kSplatLobeWords;
    vec2 rg=splatHalves(trails[o]),bn=splatHalves(trails[o+1u]);
    vec3 axis=vec3(splatSnorm(trails[o+2u]),splatSnorm(trails[o+3u]).x);
    colour+=vec3(rg,bn.x)*pow(max(dot(d,axis),0),bn.y);
  }
  return colour;
}
vec3 splatSrgbToLinear(vec3 c){
  return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),greaterThan(c,vec3(.04045)));
}
vec3 splatLinearToSrgb(vec3 c){
  c=max(c,vec3(0));
  return mix(c*12.92,1.055*pow(c,vec3(1/2.4))-.055,greaterThan(c,vec3(.0031308)));
}
// Irradiance (W/m^2) at layer point `at` facing `n` from light `base` (lighting.glsl areaLight).
vec3 splatLightIrradiance(uint base,vec3 at,vec3 n){
  vec3 l;
  vec3 facing=areaLight(base,splatTable(105u),at,l);
  return facing*max(dot(n,l),0);
}
// Relighting (section 6), an approximation, for record `j` drawn at object point `c` with captured
// colour `captured` (capture space). The albedo is the degree-0 colour, linearised; Delight pulls
// its luminance toward the capture's median and keeps the hue; the lit colour is albedo x the
// lights' diffuse plus the view-dependent rest x Captured Specular, blended with the capture by
// Light Response, all in linear light. Returns the capture space, or linear when the splat blends
// in Scene Linear (word 41), so blending stays in the Blend Space of 5.4.
vec3 splatRelit(uint j,vec3 c,vec3 captured){
  bool srgb=table[103]!=0u;
  uint b=j*kSplatWords;
  vec3 albedo=max(.28209479177387814*vec3(splatHalves(channels[b+7u]),splatHalves(channels[b+8u]).x)+.5,vec3(0));
  if(srgb){albedo=splatSrgbToLinear(albedo);captured=splatSrgbToLinear(max(captured,vec3(0)));}
  vec3 diffuse=albedo;
  float delight=splatTable(99u),luminance=dot(albedo,vec3(.2126,.7152,.0722));
  if(delight>0 && luminance>1e-5)diffuse*=mix(1.,min(splatTable(104u)/luminance,16.),delight);
  // Lit two-sided: the Exact axis is stable while orbiting, and turning it toward the camera keeps
  // an orientation seam of the stored normals (which Offset follows) from darkening a surface.
  vec3 normal=splatTowardCamera(splatSurfaceNormal(j,splatCentre(j)),splatCentre(j));
  normal=normalize(vec3(dot(splatTable3(106u),normal),dot(splatTable3(109u),normal),dot(splatTable3(112u),normal)));
  vec3 at=vec3(dot(splatTable3(80u),c),dot(splatTable3(84u),c),dot(splatTable3(88u),c));
  vec3 irradiance=vec3(0);
  // Shadows (section 7): a receiving splat samples each shadowed light's opacity grid, and the
  // layer's particle shadow grid (particle_shadow_grid.glsl), whose lights are these.
  bool receive=(table[436]&2u)!=0u,particles=table[632]!=0u;
  vec3 grid=at+splatTable3(633u);
  for(uint l=0u;l<table[97];++l){
    vec3 light=splatLightIrradiance(116u+20u*l,at,normal);
    if(receive && l<shadowLights() && any(greaterThan(light,vec3(0))))light*=shadowTransmittance(l,at,normal,4);
    if(particles && any(greaterThan(light,vec3(0))))light*=particleShadowLayer(0u,l,grid,0.,4);
    irradiance+=light;
  }
  // The 3D Layer's environment light (words 720-749), unshadowed.
  irradiance+=environmentIrradiance(720u,normal);
  vec3 lit=max(diffuse*irradiance*.3183098861837907+(captured-albedo)*splatTable(100u),vec3(0));
  vec3 colour=mix(captured,lit,splatTable(98u));
  return srgb && table[41]==0u?splatLinearToSrgb(colour):colour;
}
// The layer point (origin-relative) of the surface at camera depth `depth` behind output pixel
// position `pixel` (pixel units): the object point whose projection rows give that pixel and
// depth, mapped through rows 80-91.
vec3 splatSurfacePoint(vec2 pixel,float depth){
  vec2 ndc=2*pixel/vec2(p.extent.xy)-1;
  vec4 r0=splatRow(0u),r1=splatRow(1u),r2=splatRow(2u),r3=splatRow(3u);
  mat3 rows=transpose(mat3((r0-ndc.x*r2).xyz,(r1-ndc.y*r2).xyz,r3.xyz));
  vec3 rhs=vec3(-(r0.w-ndc.x*r2.w),-(r1.w-ndc.y*r2.w),depth-r3.w);
  vec3 object=inverse(rows)*rhs;
  return vec3(dot(splatTable3(80u),object),dot(splatTable3(84u),object),dot(splatTable3(88u),object));
}
// The share of the Area Lights' irradiance the opacity grid blocks at layer point `at` facing
// `normal`, an approximation that treats the lights as the surface's only light (a Shadow
// Catcher's model). The normal is turned toward the camera first.
float splatBlockedShare(vec3 at,vec3 normal){
  vec3 camera=vec3(dot(splatTable3(80u),splatTable3(32u)),dot(splatTable3(84u),splatTable3(32u)),dot(splatTable3(88u),splatTable3(32u)));
  vec3 view=table[35]!=0u?-vec3(dot(splatTable3(80u),splatTable3(36u)),dot(splatTable3(84u),splatTable3(36u)),dot(splatTable3(88u),splatTable3(36u))):camera-at;
  if(dot(normal,view)<0)normal=-normal;
  float lit=0,blocked=0;
  const vec3 luminance=vec3(.2126,.7152,.0722);
  for(uint l=0u;l<shadowLights();++l){
    float light=dot(splatLightIrradiance(116u+20u*l,at,normal),luminance);
    if(!(light>0))continue;
    lit+=light;
    blocked+=light*(1-shadowTransmittance(l,at,normal,8)*particleShadowLayer(0u,l,at+splatTable3(633u),0.,8));
  }
  return lit>0?clamp(blocked/lit,0,1):0;
}
// Shadows on the 3D Layer's surfaces (section 7) behind full-resolution pixel `pixel`: the
// nearest of its Shadow Catchers (rectangles, ray cast, darkened by their Opacity) and, in a
// split plan, the surface depth of its meshes, whose normal comes from the neighbouring depths;
// a mesh with Receive Shadows off is left as it is (GS-007).
float splatSurfaceShadow(uvec2 pixel){
  float depth=splitActive()?surfaceAt(ivec2(pixel)):uintBitsToFloat(0x7f800000u);
  if(isnan(depth))depth=uintBitsToFloat(0x7f800000u);
  vec2 centre=vec2(pixel)+.5;
  // The camera ray through the pixel, linear in camera depth.
  vec3 origin=splatSurfacePoint(centre,0),ray=splatSurfacePoint(centre,1)-origin;
  int nearest=-1;float hit=depth;
  for(uint k=0u;k<min(table[636],4u);++k){
    uint c=640u+20u*k;
    vec3 n=splatTable3(c+3u);
    float facing=dot(n,ray);
    if(abs(facing)<1e-20)continue;
    float d=dot(n,splatTable3(c)-origin)/facing;
    if(!(d>p.clip.x) || !(d<hit))continue;
    vec3 q=origin+ray*d-splatTable3(c);
    if(abs(dot(q,splatTable3(c+6u)))>splatTable(c+12u) || abs(dot(q,splatTable3(c+9u)))>splatTable(c+13u))continue;
    nearest=int(k);hit=d;
  }
  if(nearest>=0){
    uint c=640u+20u*uint(nearest);
    return splatTable(c+14u)*splatBlockedShare(origin+ray*hit,splatTable3(c+3u));
  }
  if(isinf(depth) || surfaceExcluded(ivec2(pixel)))return 0;
  vec3 at=splatSurfacePoint(centre,depth);
  vec3 edge[2];
  for(int k=0;k<2;++k){
    ivec2 offset=k==0?ivec2(1,0):ivec2(0,1);
    float ahead=surfaceAt(ivec2(pixel)+offset),behind=surfaceAt(ivec2(pixel)-offset);
    // The neighbour on the same surface: the nearer depth of the two sides.
    bool forward=abs(ahead-depth)<=abs(behind-depth);
    float other=forward?ahead:behind;
    if(isinf(other) || isnan(other))return 0;
    edge[k]=(splatSurfacePoint(centre+vec2(forward?offset:-offset),other)-at)*(forward?1.:-1.);
  }
  vec3 normal=cross(edge[0],edge[1]);
  float length2=dot(normal,normal);
  if(!(length2>0))return 0;
  return splatBlockedShare(at,normal*inversesqrt(length2));
}
// The x range of the ellipse q^T A q <= k2 (A = conic a, b, c) over the band y0 <= y <= y1,
// relative to its centre; empty (x > y) when the band misses it.
vec2 splatBandRange(vec3 conic,float k2,float y0,float y1){
  float a=conic.x,b=conic.y,c=conic.z,det=a*c-b*b;
  float reach=sqrt(max(k2*c/det,0)),turn=-b/c*reach;
  float right=-1e30,left=1e30;
  // The extreme points lie at (+reach, turn) and (-reach, -turn).
  if(turn>=y0 && turn<=y1)right=reach;
  if(-turn>=y0 && -turn<=y1)left=-reach;
  for(uint e=0u;e<2u;++e){
    float y=e==0u?y0:y1,disc=k2*a-det*y*y;
    if(disc<0)continue;
    float root=sqrt(disc);
    right=max(right,(-b*y+root)/a);left=min(left,(-b*y-root)/a);
  }
  return vec2(left,right);
}
// Visits the tiles of `rect` (16-pixel tiles in the layer) the ellipse touches, row by
// row; counts them, and with `emit` writes their pairs from `offset` (at most n).
uint splatTiles(vec2 centre,vec3 conic,float k2,uvec4 rect,uint layer,bool emit,uint n,uint offset,uint record){
  uint count=0u;
  for(uint ty=rect.y;ty<rect.w;++ty){
    vec2 span=splatBandRange(conic,k2,float(ty)*16.-centre.y,float(ty+1u)*16.-centre.y);
    if(span.x>span.y)continue;
    int lo=max(int(rect.x),int(floor((centre.x+span.x)/16.)));
    int hi=min(int(rect.z),int(floor((centre.x+span.y)/16.))+1);
    for(int tx=lo;tx<hi;++tx){
      if(emit && count<n)pairs[offset+count]=uvec2(work[layer+7u]+ty*work[layer+6u]+uint(tx),record);
      ++count;
    }
  }
  return count;
}
// A particle drawn with the Splat look (gaussian-splats.md 8; tiles.comp stage 0): its inherited
// covariance (state channels 19-20, particles.comp) turned by its orientation and scaled by
// `grow` (Size over Life x Size Variation), projected through the capture's footprint as stage
// 15 projects a splat. `rows` are the particle frame's projection rows, `center` its layer pixel,
// `lit` its colour, `alpha` its look opacity. Returns its tile count; zero draws nothing.
uint splatParticleRecord(uint o,uint i,uint look,uint source,vec4 point,vec4 rows[4],float w,float depth,
                         vec2 center,float scale,float sigma,uint layer,vec3 lit,float alpha,bool normal,float grow){
  uint packed=channels[20u*p.ids.x+source];
  vec3 s=exp(vec3(unpackHalf2x16(channels[19u*p.ids.x+source]),unpackHalf2x16(packed).x))*grow;
  float opacity=alpha*float(packed>>16u)/65535.;
  vec4 turn=cardOrientation(look,source);
  mat3 rotation=mat3(quatRotate(turn,vec3(1,0,0)),quatRotate(turn,vec3(0,1,0)),quatRotate(turn,vec3(0,0,1)));
  vec2 size=vec2(p.extent.xy);
  float x=dot(rows[0],point),y=dot(rows[1],point);
  vec3 jx=.5*size.x*(rows[0].xyz*w-x*rows[2].xyz)/(w*w),jy=.5*size.y*(rows[1].xyz*w-y*rows[2].xyz)/(w*w);
  vec3 ax=(jx*rotation)*s,ay=(jy*rotation)*s;
  vec3 cov=vec3(dot(ax,ax),dot(ax,ay),dot(ay,ay));
  // The classic training filter; depth of field widens the footprint and keeps its integral.
  cov.xz+=.3;
  float sharp=max(cov.x*cov.z-cov.y*cov.y,0);
  cov.xz+=sigma*sigma;
  float compensation=sqrt(sharp/max(cov.x*cov.z-cov.y*cov.y,1e-30));
  opacity*=compensation;
  float cutoff=compensation/255.;
  cov*=scale*scale;
  float det=cov.x*cov.z-cov.y*cov.y;
  float k2=opacity>cutoff?min(9.,2*log(opacity/cutoff)):0.;
  if(!(k2>0 && det>0))return 0u;
  vec3 conic=vec3(cov.z,-cov.y,cov.x)/det;
  vec2 reach=sqrt(k2*cov.xz);
  vec2 extent=vec2(work[layer+6u],(work[layer+5u]+15u)/16u);
  uvec4 rect=uvec4(clamp(floor((center-reach)/16),vec2(0),extent),clamp(floor((center+reach)/16)+1,vec2(0),extent));
  uint n=splatTiles(center,conic,k2,rect,layer,false,0u,0u,i);
  float support=max(reach.x,reach.y);
  vec3 shaded=depthFog(lit*opacity,opacity,depth);
  store4(o,vec4(center,support,normal?1:0));
  store4(o+4u,vec4(kSplatShape,cutoff,1,1/max(support,1e-10)));
  store4(o+8u,vec4(shaded,opacity));
  float peak=max(shaded.r,max(shaded.g,shaded.b));
  atomicMax(prefix[256],floatBitsToUint(normal?(opacity>0?peak/opacity:0):uintBitsToFloat(0x7f800000u)));
  work[o+12u]=rect.x|(rect.y<<16u);work[o+13u]=rect.z|(rect.w<<16u);work[o+14u]=layer;
  work[o+18u]=0u;work[o+19u]=floatBitsToUint(support);
  store4(o+20u,vec4(conic,k2));
  work[o+uint(p.emission.w)-2u]=floatBitsToUint(depth);
  work[o+uint(p.emission.w)-1u]=floatBitsToUint(sqrt(k2)*max(max(s.x,s.y),s.z));
  return n;
}
