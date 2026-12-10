// Splat-mode stages of tiles.comp (gaussian-splats.md 5.1). Per frame:
//   13  cull and depth key per splat; per-block visible counts (stage 1 scans them)
//   14  scatter visible (key, splat) pairs in splat order; word 52 keeps the count
//   then stages 3-5 over eight 4-bit digits sort the pairs by depth key (stable)
//   15  project each visible splat in depth order into its tiled source record and
//       count its tiles exactly; stages 1, 2 and 6-12 then run as for particles.
// Stage 13 parks each splat's key, visibility and block-local offset in its own
// source record, which stage 15 later overwrites in depth order.
void splatStage(uint stage,uint lane,uint block,uint i){
  uint total=splatCount();
  if(stage==13u){
    if(block>=p.extent.w)return;
    float depth;bool visible=i<total && splatVisible(i,depth);
    uint offset=scan(visible?1u:0u,lane);
    if(i<total){uint o=sourceAt(i);work[o]=splatDepthKey(depth);work[o+1u]=visible?1u:0u;work[o+2u]=offset;}
    if(lane==255u)work[p.offsets.y+block]=prefix[lane];
    return;
  }
  if(stage==14u){
    if(i==0u)work[52]=work[3];
    if(i>=total || block>=p.extent.w)return;
    uint o=sourceAt(i);
    if(work[o+1u]!=0u)pairs[work[p.offsets.y+block]+work[o+2u]]=uvec2(work[o],i);
    return;
  }
  // Stage 15: record i of the depth order (far to near).
  if(block>=p.extent.w)return;
  if(lane==0u)prefix[256]=0u;barrier();
  uint n=0u,o=sourceAt(i);
  if(i<work[52]){
    uint j=pairs[i].y;
    vec3 c=splatPlaced(j);vec4 point=vec4(c,1);
    vec4 r0=splatRow(0u),r1=splatRow(1u),r2=splatRow(2u);
    float w=dot(r2,point),depth=dot(splatRow(3u),point),x=dot(r0,point),y=dot(r1,point);
    vec2 size=vec2(p.extent.xy);
    vec2 center=(vec2(x,y)/w+1)*.5*size;
    // Object space -> output pixels: the Jacobian rows of the projection at the centre,
    // which carry the object transform (M Sigma M^T) and the perspective together.
    vec3 jx=.5*size.x*(r0.xyz*w-x*r2.xyz)/(w*w),jy=.5*size.y*(r1.xyz*w-y*r2.xyz)/(w*w);
    mat3 rotation=splatRotationMatrix(j);
    vec3 s=exp(splatLogScale(j))*splatSizeScale(j);
    // Sigma = R S^2 R^T; projected through J: J R S (J R S)^T.
    vec3 ax=(jx*rotation)*s,ay=(jy*rotation)*s;
    vec3 cov=vec3(dot(ax,ax),dot(ax,ay),dot(ay,ay));
    float opacity=splatOpacity(j)*splatOpacityScale(j);
    // The training rasterizer's screen-space filter; antialiased captures keep their
    // opacity integral with the compensation sqrt(det / det_filtered).
    float smoothing=splatTable(39u),before=cov.x*cov.z-cov.y*cov.y;
    cov.xz+=smoothing;
    if(table[40]!=0u)opacity*=sqrt(max(before,0)/max(cov.x*cov.z-cov.y*cov.y,1e-30));
    // Depth of field and motion blur convolve the splat: the variances add, and the opacity
    // scales by sqrt(det / det_widened) so each splat keeps its integral (exact for Gaussians).
    float sharp=max(cov.x*cov.z-cov.y*cov.y,0);
    float sigma=uintBitsToFloat(work[34])*abs(depth-uintBitsToFloat(work[33]))/(work[35]!=0u?max(depth,1e-30):1)/sqrt(8.);
    cov.xz+=sigma*sigma;
    // Motion blur: a box shutter sweeping the centre by d adds the variance d d^T / 12,
    // capped like particle streaks so one frame's tile pairs stay bounded.
    if(table[44]!=0u){
      vec2 d=splatScreen(64u,point,size)-splatScreen(48u,point,size);
      if(!any(isnan(d)) && !any(isinf(d))){
        float len=length(d);
        if(len>256.)d*=256./len;
        cov+=vec3(d.x*d.x,d.x*d.y,d.y*d.y)/12.;
      }
    }
    // The 1/255 cut scales with it, so a defocused splat keeps the reach and the faint
    // contributions of its sharp footprint instead of fading out.
    float compensation=sqrt(sharp/max(cov.x*cov.z-cov.y*cov.y,1e-30));
    opacity*=compensation;
    float cutoff=compensation/255.;
    float aperture=uintBitsToFloat(work[30]);
    center+=aperture>0?.5*aperture*(depth-uintBitsToFloat(work[33]))/(work[35]!=0u?max(depth,1e-30):1)*passSample().xy:vec2(0);
    uint layer=40u;while(layer+16u<40u+16u*work[32] && depth>=uintBitsToFloat(work[layer+1u]))layer+=16u;
    float scale=uintBitsToFloat(work[layer+2u]);
    cov*=scale*scale;center*=scale;
    float det=cov.x*cov.z-cov.y*cov.y;
    // Opacity-aware extent: where o*exp(-d^2/2) reaches the cut, at most 3 sigma.
    float k2=opacity>cutoff?min(9.,2*log(opacity/cutoff)):0.;
    if(k2>0 && det>0 && !any(isnan(center)) && !any(isinf(center))){
      vec3 conic=vec3(cov.z,-cov.y,cov.x)/det;
      vec2 reach=sqrt(k2*cov.xz);
      vec2 extent=vec2(work[layer+6u],(work[layer+5u]+15u)/16u);
      uvec4 rect=uvec4(clamp(floor((center-reach)/16),vec2(0),extent),clamp(floor((center+reach)/16)+1,vec2(0),extent));
      n=splatTiles(center,conic,k2,rect,layer,false,0u,0u,i);
      vec3 view=table[35]!=0u?splatTable3(36u):normalize(c-splatTable3(32u));
      vec3 colour=splatColour(j,view);
      if(table[96]!=0u)colour=splatRelit(j,c,colour);
      else if(table[41]!=0u)colour=splatSrgbToLinear(colour);
      float support=max(reach.x,reach.y);
      store4(o,vec4(center,support,1));
      store4(o+4u,vec4(kSplatShape,cutoff,1,1/max(support,1e-10)));
      store4(o+8u,vec4(colour*opacity,opacity));
      work[o+12u]=rect.x|(rect.y<<16u);work[o+13u]=rect.z|(rect.w<<16u);work[o+14u]=layer;
      work[o+18u]=0u;work[o+19u]=floatBitsToUint(support);
      store4(o+20u,vec4(conic,k2));
      work[o+uint(p.emission.w)-2u]=floatBitsToUint(depth);
      work[o+uint(p.emission.w)-1u]=floatBitsToUint(sqrt(k2)*max(max(s.x,s.y),s.z)*splatTable(43u));
      vec3 lit=abs(colour);
      atomicMax(prefix[256],floatBitsToUint(max(lit.r,max(lit.g,lit.b))));
    }
  }
  if(i<work[52])work[o+15u]=n;
  uint offset=scan(n,lane);
  if(i<work[52]){work[o+16u]=n;work[o+17u]=offset;}
  if(lane==255u)work[p.offsets.y+block]=prefix[lane];
  if(lane==0u && prefix[256]!=0u)atomicMax(work[25],prefix[256]);
}
