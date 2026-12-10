#include "skia_fragment_shift_analysis.inc"

sk_sp<SkShader> fragment_shift_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader image; uniform shader analysis;
    uniform shader breakup; uniform shader structureScale; uniform shader fragmentReveal;
    uniform shader displacement;
    uniform shader detailPreservation; uniform shader structurePreservation;
    uniform shader randomness; uniform shader evolution; uniform shader direction;
    uniform shader grouping;
    uniform float2 origin; uniform float2 frame; uniform float analysisEdge;
    uniform float2 seed; uniform int mode; uniform int directional;

    float hash2(float2 key) {
      float3 p=fract(float3(key.x,key.y,key.x)*float3(.1031,.1030,.0973)+float3(seed,seed.x));
      p+=dot(p,p.yzx+33.33);
      return fract((p.x+p.y)*p.z);
    }
    float hash(float key) { return hash2(float2(key)); }
    float2 patternVector(float id) {
      return float2(hash(id+17),hash(id+83))*2-1;
    }
    // The material Perlin kernel's gradient interpolation and quintic fade,
    // using this effect's repeatable float hash (including on ES2 backends).
    float gradientDot(float2 cell, float2 delta) {
      float angle=floor(hash2(cell)*16.0)*.39269908169872414;
      return dot(float2(cos(angle),sin(angle)),delta);
    }
    float perlin(float2 p) {
      float2 cell=floor(p), f=fract(p), u=f*f*f*(f*(f*6-15)+10);
      float a=mix(gradientDot(cell,f),gradientDot(cell+float2(1,0),f-float2(1,0)),u.x);
      float b=mix(gradientDot(cell+float2(0,1),f-float2(0,1)),
                  gradientDot(cell+float2(1),f-float2(1)),u.x);
      return mix(a,b,u.y)*1.4142135623730951;
    }
    float2 noiseVector(float2 p) {
      return float2(perlin(p),perlin(p+float2(37.17,11.79)));
    }
    float2 noiseMotion(float2 phase, float time) {
      // Oblique travel through gradient noise has no shared pauses or sine
      // period. Subtract the origin so Evolution zero retains the seeded layout.
      if(time==0) return float2(0);
      return (noiseVector(phase+float2(.43,.31)*time)-noiseVector(phase))*1.5;
    }
    float2 flow(float2 center) {
      float2 p=center/frame*4, cell=floor(p), t=fract(p);
      t=t*t*(3-2*t);
      float id=cell.x+cell.y*31+100003;
      return mix(mix(patternVector(id),patternVector(id+1),t.x),
                 mix(patternVector(id+31),patternVector(id+32),t.x),t.y);
    }
    float4 moment(float2 position, float span) {
      float level=clamp(floor(log2(max(span*.5,1))),0,log2(analysisEdge));
      float edge=analysisEdge/exp2(level);
      float2 offset=level<.5 ? float2(0) : float2(analysisEdge,analysisEdge-2*edge);
      return analysis.eval(offset+clamp(position/frame*edge,float2(.5),float2(edge-.5)));
    }
    float colorKey(float3 c) {
      float2 opponent=float2(2*c.r-c.g-c.b,1.7320508*(c.g-c.b));
      float hue=dot(opponent,opponent)>1e-8 ? atan(opponent.y,opponent.x)/6.2831853 : 0;
      return fract(hue+hash(923))*.8+dot(c,float3(.2126,.7152,.0722))*.2;
    }
    float2 steer(float2 delta, float angle) {
      if(directional==0) return delta;
      float2 axis=float2(cos(angle),sin(angle));
      // Inverse sampling: source coordinates move opposite to visible travel.
      return -axis*(length(delta)*.65+dot(delta,axis)*.35);
    }
    float2 wrapRegion(float2 p, float2 lo, float2 size) {
      return lo+mod(p-lo,size);
    }
    float4 main(float2 p) {
      float2 q=p-origin;
      if(any(lessThan(q,float2(0))) || any(greaterThanEqual(q,frame))) return float4(0);
      float minSize=max(1,min(frame.x,frame.y)/analysisEdge)*2;
      float octaves=max(log2(min(frame.x,frame.y)/minSize),1);
      float2 lo=float2(0), size=frame;
      float id=1, groupAngle=0, revealAngle=0, revealDelay=0;
      bool contracted=false, hasGroup=false;
      for(int depth=0; depth<15; ++depth) {
        // Uneven seeded binary cuts follow the nested Grid Split model. Image
        // moments stop broad quiet regions early and refine detailed regions.
        // Neither Breakup nor Evolution changes this source hierarchy.
        float span=min(size.x/frame.x,size.y/frame.y)*analysisEdge;
        float4 a=moment(lo+size*float2(.25,.25),span);
        float4 b=moment(lo+size*float2(.75,.25),span);
        float4 c=moment(lo+size*float2(.25,.75),span);
        float4 d=moment(lo+size*float2(.75,.75),span);
        float4 mean=(a+b+c+d)*.25;
        float variance=max(0,mean.a-dot(mean.rgb,mean.rgb)/3);
        float boundary=length(a.rgb+c.rgb-b.rgb-d.rgb)+length(a.rgb+b.rgb-c.rgb-d.rgb);
        bool leaf=depth==14 || min(size.x,size.y)<minSize ||
            variance<.00035*mix(.7,1.3,hash(id+91));
        // Each source fragment/group has one stable Fields sample. All its
        // pixels share the same native control values, even while it moves.
        // An inactive parent must still visit independently affected children.
        float2 fieldPoint=origin+lo+size*.5;
        float amount=clamp(breakup.eval(fieldPoint).r,0,1);
        float distance=clamp(displacement.eval(fieldPoint).r,0,1);
        float maxSize=min(frame.x,frame.y)*clamp(structureScale.eval(fieldPoint).r,.001,1);
        float detail=clamp(detailPreservation.eval(fieldPoint).r,0,1);
        float structure=clamp(structurePreservation.eval(fieldPoint).r,0,1);
        float random=clamp(randomness.eval(fieldPoint).r,0,1), time=evolution.eval(fieldPoint).r;
        float together=clamp(grouping.eval(fieldPoint).r,0,1), angle=direction.eval(fieldPoint).r;
        float extent=sqrt(size.x*size.y);
        float rank=clamp(log2(max(extent/minSize,1))/octaves,0,1);
        // Start with several neighboring parent groups, bounded by Fragment
        // Size. At full Grouping their children inherit the parent's transport
        // instead of accumulating their own independent offsets beneath it.
        bool groupRoot=!hasGroup && (leaf || (depth>=2 && extent<=maxSize));
        float independent=hasGroup ? 1-together : 1;
        float activationRank=groupRoot && !leaf ? rank*(1-together) : rank;
        float onset=.015+.7*activationRank+detail*(1-activationRank)*.23;
        float active=smoothstep(onset,mix(.6,1.0,activationRank),amount);
        float allowed=smoothstep(.45,1.0,clamp(maxSize/extent,0,1));
        float protect=(1-structure*rank*.9)*(1-structure*smoothstep(.04,.6,boundary)*.85);
        float freedom=1-detail*(1-rank)*.85;
        float strength=active*distance*allowed*protect;
        bool horizontal=size.x>size.y*3.5 ||
            (size.y<size.x*3.5 && hash(id+37)<.5);
        float ratio=mix(.24,.76,hash(id+53));
        float ownAngle=directional!=0 ? angle :
            (horizontal ? 0 : 1.57079632679)+(hash(id+1709)<.5 ? 3.14159265359 : 0);
        float ownDelay=depth==0 ? 0 : hash(id+2081)*.3;
        if(hasGroup) {
          // Continuous parent inheritance: small values share a nearby parent;
          // large values retain the common ancestor's direction and schedule.
          // Unwrap against the fixed group orientation, not an interpolated
          // parent: changing Grouping must not flip at an antipodal angle.
          ownAngle=groupAngle+mod(ownAngle-groupAngle+3.14159265359,6.28318530718)-3.14159265359;
          revealAngle=mix(ownAngle,revealAngle,together);
          revealDelay=mix(ownDelay,revealDelay,together);
        } else {
          revealAngle=ownAngle; revealDelay=ownDelay;
        }
        if(groupRoot) { hasGroup=true; groupAngle=ownAngle; }
        // Each fragment follows its own continuous Perlin path. Randomness zero
        // gives ordered travel; Flow samples a shared spatially coherent path.
        float2 regular=float2(.921061,.389418)*.65;
        float2 travel=mix(regular,patternVector(id),random);
        float2 phase=patternVector(id+4093)*23.7+float2(41.13,53.79);
        float2 motion=mix(regular*(time*.4),noiseMotion(phase,time),random);
        if(mode==1) {
          travel=mix(regular,flow(lo+size*.5),random)*1.6;
          phase=(lo+size*.5)/frame*4+float2(71.13,53.79);
          motion=mix(regular*(time*.4),noiseMotion(phase,time),random)*1.6;
        }
        if(mode==2) {
          float2 radial=lo+size*.5-frame*.5;
          radial/=max(length(radial),1.0);
          travel-=radial*.45;
        }
        if(mode==4) { travel*=.35; motion*=.35; }
        float2 gain=min(size,float2(extent))*strength*freedom*independent*.42;
        float2 moving=motion*gain;
        if(directional!=0) {
          // Signed projection preserves the noise path's smooth reversals;
          // rectifying its length would add a bounce whenever it crosses zero.
          float2 axis=float2(cos(angle),sin(angle));
          moving=-axis*dot(moving,axis);
        }
        float2 delta=steer(travel*gain,angle)+moving;
        if(mode==3 && !leaf) {
          float3 first=horizontal ? (a.rgb+c.rgb)*.5 : (a.rgb+b.rgb)*.5;
          float3 second=horizontal ? (b.rgb+d.rgb)*.5 : (c.rgb+d.rgb)*.5;
          // Exchanging unequal siblings is a cyclic translation, preserving
          // their source pixels and sizes. Repeating down the tree groups color.
          float exchange=colorKey(first)>colorKey(second) ? ratio : 0;
          float2 ordered=horizontal ? float2(size.x*exchange,0) : float2(0,size.y*exchange);
          delta=steer(ordered,angle)*strength*freedom*independent+delta*.12;
        }
        q=wrapRegion(q+mod(delta,size),lo,size);
        if((mode==2 && (leaf || groupRoot)) || (mode==4 && !contracted && (depth==2 || leaf))) {
          float squeeze=strength*freedom*(mode==4 ? .86 : .64*(leaf ? independent : together));
          float2 anchor=lo+size*(.5+patternVector(id+701)*.2*random);
          q=anchor+(q-anchor)/max(1-squeeze,.1);
          if(any(lessThan(q,lo)) || any(greaterThanEqual(q,lo+size))) return float4(0);
          // Scatter opens a shared footprint around grouped children; Collapse
          // contracts its major regions once.
          contracted=true;
        }
        if(leaf) {
          // Slide full-size material into its fixed cell. Clipping opens the
          // piece from an edge without resizing or wrapping the reveal offset.
          float visible=clamp(fragmentReveal.eval(fieldPoint).r,0,1);
          visible=clamp((visible-revealDelay)/(depth==0 ? 1 : .7),0,1);
          if(visible<=0) return float4(0);
          float2 axis=float2(cos(revealAngle),sin(revealAngle));
          float2 through=size/max(abs(axis),float2(.00001));
          q+=axis*min(through.x,through.y)*(1-visible);
          if(any(lessThan(q,lo)) || any(greaterThanEqual(q,lo+size))) return float4(0);
          break;
        }
        float cut=(horizontal ? lo.x : lo.y)+(horizontal ? size.x : size.y)*ratio;
        bool second=horizontal ? q.x>=cut : q.y>=cut;
        id=id*2+(second ? 1.0 : 0.0);
        if(horizontal) {
          if(second) { size.x=lo.x+size.x-cut; lo.x=cut; } else size.x=cut-lo.x;
        } else {
          if(second) { size.y=lo.y+size.y-cut; lo.y=cut; } else size.y=cut-lo.y;
        }
      }
      return image.eval(origin+clamp(q,float2(.5),max(frame-.5,float2(.5))));
    }
  )");
  if (!runtime || !input) return nullptr;
  if (!effect.fragment_shift_source_bounds.empty()) source_bounds = effect.fragment_shift_source_bounds;
  if (source_bounds.empty()) return nullptr;
  const auto& value = effect.fragment_shift;
  if (field_support(effect, "fragment_shift.reveal", value.reveal) <= 0)
    return SkShaders::Color(SK_ColorTRANSPARENT);
  bool reveal_identity = value.reveal == 1;
  for (const auto& map : effect.parameter_maps)
    if (map.property == "fragment_shift.reveal") reveal_identity = map.minimum >= 1;  // conservative for every map kind
  if (reveal_identity && (field_support(effect, "fragment_shift.breakup", value.breakup) <= 0 ||
      field_support(effect, "fragment_shift.displacement", value.displacement) <= 0))
    return input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  const SkV2 origin{float((source_bounds.x-bounds.x)*scale), float((source_bounds.y-bounds.y)*scale)};
  const SkV2 frame{float(source_bounds.width*scale), float(source_bounds.height*scale)};
  const auto data = fragment_image_analysis(target, input, origin, frame, metrics);
  if (!data.atlas) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  const auto bind = [&](const char* child, const char* property, double base, double multiplier = 1) {
    auto shader = effect_parameter(effect, property, base, bounds, scale, multiplier);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  if (!bind("breakup", "fragment_shift.breakup", value.breakup) ||
      !bind("structureScale", "fragment_shift.scale", value.scale) ||
      !bind("fragmentReveal", "fragment_shift.reveal", value.reveal) ||
      !bind("displacement", "fragment_shift.displacement", value.displacement) ||
      !bind("detailPreservation", "fragment_shift.detail_preservation", value.detail_preservation) ||
      !bind("structurePreservation", "fragment_shift.structure_preservation", value.structure_preservation) ||
      !bind("randomness", "fragment_shift.randomness", value.randomness) ||
      !bind("evolution", "fragment_shift.evolution", value.evolution) ||
      !bind("direction", "fragment_shift.direction", value.direction, .017453292519943295) ||
      !bind("grouping", "fragment_shift.grouping", value.grouping)) return nullptr;
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("analysis") = data.atlas->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("origin") = origin; builder.uniform("frame") = frame;
  std::uint32_t seed = value.seed;
  seed ^= seed >> 16; seed *= 0x7feb352dU; seed ^= seed >> 15; seed *= 0x846ca68bU; seed ^= seed >> 16;
  builder.uniform("analysisEdge") = float(data.edge);
  builder.uniform("seed") = SkV2{float(seed & 65535U)/65536.f, float(seed >> 16)/65536.f};
  builder.uniform("mode") = int(value.mode); builder.uniform("directional") = value.directional ? 1 : 0;
  return builder.makeShader();
}
