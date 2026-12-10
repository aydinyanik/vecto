// Single bounded GPU pass; the virtual byte stream never leaves the renderer.
sk_sp<SkShader> databend_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source_bounds, double scale, const sk_sp<SkImage>& input) {
  static const auto runtime = effect_field_runtime((std::string(kLightAlphaSksl) + kColorAdjustmentMath + R"(
    uniform shader image;
    uniform shader density; uniform shader chunkSize; uniform shader readOffset;
    uniform shader rowStride; uniform shader channelOffset; uniform shader bitMask;
    uniform float2 origin; uniform float2 frame; uniform float2 grid; uniform float2 seed;
    uniform float evolution; uniform int mode; uniform int operation; uniform int preserveAlpha;

    float hash(float2 key) {
      float3 p=fract(float3(key.x,key.y,key.x)*float3(.1031,.1030,.0973)+float3(seed,seed.x));
      p+=dot(p,p.yzx+33.33);
      return fract((p.x+p.y)*p.z);
    }
    float2 cellPoint(float index) {
      return origin+(float2(mod(index,grid.x),floor(index/grid.x))+.5)*frame/grid;
    }
    // Select a byte channel without dynamic vector indexing (also valid on ES2).
    // Returns (byte, alpha, color weight); zero-alpha light keeps its own weight.
    float3 readByte(float index, float offset) {
      float sourceIndex=mod(index+floor(offset/3),grid.x*grid.y);
      float4 pixel=image.eval(cellPoint(sourceIndex));
      float3 rgb=lightStraight(pixel,1e-6);
      float channel=mod(offset,3);
      return float3(channel<1 ? rgb.r : channel<2 ? rgb.g : rgb.b,pixel.a,lightWeight(pixel,1e-6));
    }
    float damage(float value, float mask) {
      float byte=floor(clamp(value,0,1)*255+.5), weight=1;
      for(int bit=0;bit<8;++bit) {
        float selected=mod(floor(mask/weight),2), present=mod(floor(byte/weight),2);
        byte+=selected*(operation==0 ? 1-2*present : -present)*weight;
        weight*=2;
      }
      return byte/255;
    }
    half4 main(float2 p) {
      half4 original=image.eval(p);
      float2 local=(p-origin)/frame;
      if(any(lessThan(local,float2(0))) || any(greaterThanEqual(local,float2(1)))) return original;
      float2 cell=floor(local*grid);
      float index=cell.x+cell.y*grid.x;
      float2 rowCenter=origin+float2(.5,(cell.y+.5)/grid.y)*frame;
      float count=clamp(floor(chunkSize.eval(rowCenter).r+.5),1,4096);
      float chunk=floor(index/count);
      float2 anchor=cellPoint(min(chunk*count+floor(count*.5),grid.x*grid.y-1));
      float probability=clamp(density.eval(anchor).r,0,1);
      if(probability<=0) return original;
      // Advance the pattern index without wrapping or ping-ponging. Stable per-chunk
      // rates stagger transitions instead of making the whole image pulse together.
      float position=evolution*(.75+.5*hash(float2(chunk,17.37)));
      float pattern=floor(position);
      float first=hash(float2(chunk,pattern))<probability ? 1 : 0;
      float next=hash(float2(chunk,pattern+1))<probability ? 1 : 0;
      float amount=mix(first,next,smoothstep(0,1,fract(position)));
      if(amount<=0) return original;
      float alpha=original.a, weight=lightWeight(float4(original),1e-6);
      float3 rgb;
      if(mode==0) {
        float offset=floor(readOffset.eval(anchor).r+.5);
        float stride=floor(rowStride.eval(anchor).r+.5);
        float spacing=floor(channelOffset.eval(anchor).r+.5);
        if(offset==0 && stride==0 && spacing==0) return original;
        float shift=offset+cell.y*stride;
        float3 r=readByte(index,shift);
        float3 g=readByte(index,shift+1+spacing);
        float3 b=readByte(index,shift+2+spacing*2);
        rgb=float3(r.x,g.x,b.x);
        if(preserveAlpha==0) {alpha=r.y; weight=r.z;}
      } else {
        float mask=clamp(floor(bitMask.eval(anchor).r+.5),0,255);
        if(mask==0) return original;
        float4 source=image.eval(cellPoint(index));
        float3 straight=lightStraight(source,1e-6);
        rgb=float3(decode(damage(encode(straight.r),mask)),
                   decode(damage(encode(straight.g),mask)),
                   decode(damage(encode(straight.b),mask)));
        if(preserveAlpha==0) {alpha=damage(source.a,mask); weight=damage(lightWeight(source,1e-6),mask);}
      }
      return mix(original,half4(rgb*weight,alpha),half(amount));
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  if (!effect.databend_source_bounds.empty()) source_bounds = effect.databend_source_bounds;
  if (source_bounds.empty()) return nullptr;
  const auto& value = effect.databend;
  SkRuntimeEffectBuilder builder(runtime);
  const auto bind = [&](const char* child, const char* name, double base) {
    auto shader = effect_parameter(effect, name, base, bounds, scale);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  if (!bind("density", "databend.density", value.density) ||
      !bind("chunkSize", "databend.chunk_size", value.chunk_size) ||
      !bind("readOffset", "databend.read_offset", value.read_offset) ||
      !bind("rowStride", "databend.row_stride", value.row_stride) ||
      !bind("channelOffset", "databend.channel_offset", value.channel_offset) ||
      !bind("bitMask", "databend.bit_mask", value.bit_mask)) return nullptr;
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest));
  builder.uniform("origin") = SkV2{float((source_bounds.x-bounds.x)*scale), float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("frame") = SkV2{float(source_bounds.width*scale), float(source_bounds.height*scale)};
  // Split pixel/channel addressing keeps every integer below float's 2^24 limit.
  // This bound is based on owner-local units, independent of preview/zoom quality.
  builder.uniform("grid") = SkV2{float(std::clamp(std::ceil(source_bounds.width/value.cell_size),1.,2048.)),
      float(std::clamp(std::ceil(source_bounds.height/value.cell_size),1.,2048.))};
  std::uint32_t seed = value.seed;
  seed ^= seed >> 16; seed *= 0x7feb352dU; seed ^= seed >> 15; seed *= 0x846ca68bU; seed ^= seed >> 16;
  builder.uniform("seed") = SkV2{float(seed & 65535U)/65536.f, float(seed >> 16)/65536.f};
  builder.uniform("evolution") = float(value.evolution);
  builder.uniform("mode") = int(value.mode);
  builder.uniform("operation") = int(value.bit_operation);
  builder.uniform("preserveAlpha") = value.preserve_alpha ? 1 : 0;
  return builder.makeShader();
}
