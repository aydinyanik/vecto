#include "skia_gradient_color_space.inc"

// Upload authored stop data, not a rasterized ramp. Segment lookup, interpolation
// and inverse OKLCH conversion run per fragment for the full 256-stop ramp.
sk_sp<SkShader> parameter_texture_shader(const std::vector<std::array<float,4>>& data,
                                        int width, int height) {
  // Ganesh can silently convert unsupported float image formats to RGBA8. Pack
  // each float's bits in one raw RGBA8 texel instead, including signed/HDR data.
  std::vector<std::array<std::uint8_t,4>> packed;
  packed.reserve(data.size()*4U);
  for(const auto& values:data) for(const float value:values) {
    const auto bits=std::bit_cast<std::uint32_t>(value);
    packed.push_back({std::uint8_t(bits>>24U),std::uint8_t(bits>>16U),
        std::uint8_t(bits>>8U),std::uint8_t(bits)});
  }
  const auto info=SkImageInfo::Make(width*4,height,kRGBA_8888_SkColorType,kUnpremul_SkAlphaType);
  const auto image=SkImages::RasterFromData(info,
      SkData::MakeWithCopy(packed.data(),packed.size()*sizeof(packed.front())),info.minRowBytes());
  return image ? image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kNearest)) : nullptr;
}

constexpr std::string_view parameter_texture_source() noexcept {
  return R"(
    float parameterValue(float4 encoded) {
      float4 bytes=floor(encoded*255.0+0.5);
      float exponent=mod(bytes.r,128.0)*2.0+floor(bytes.g/128.0);
      float fraction=(mod(bytes.g,128.0)*65536.0+bytes.b*256.0+bytes.a)/8388608.0;
      float value=exponent==0.0 ? exp2(-126.0)*fraction : exp2(exponent-127.0)*(1.0+fraction);
      return bytes.r>=128.0 ? -value : value;
    }
  )";
}

template<class Value> struct ParameterTextureCache final {
  struct Entry { std::vector<Value> values; sk_sp<SkShader> shader; std::uint64_t cmyk_identity{};
    core::BlendColorSpace space{core::BlendColorSpace::oklch}; bool longest_hue_route{}; };
  std::array<Entry,32> entries;
  std::size_t next{};
};
ParameterTextureCache<core::GradientStop>& gradient_ramp_cache() {
  return render_caches().get<ParameterTextureCache<core::GradientStop>>();
}

std::string gradient_ramp_source() {
  return std::string(gradient_color_space_source()) + R"(
    uniform float stopCount;
    uniform shader stopData;
    // GradientRampWindow: (1/scale, pivot, offset modulo 2). Scale and pivot apply
    // before Spread; Repeat/Reflect slide by the offset before Spread too, while
    // Pad turns its colors after clamping (turnCoordinate).
    uniform float3 rampWindow;
    float windowCoordinate(float t) { return (t-rampWindow.y)*rampWindow.x+rampWindow.y; }
    float turnCoordinate(float u) {
      float turn=fract(rampWindow.z);
      if (turn<=0.0) return u;
      u-=turn;
      return u<0.0 ? u+1.0 : u;
    }

    float stopOffset(float i) {
      return parameterValue(stopData.eval(float2(i*4.0+0.5,0.5)));
    }
    float4 stopVector(float i, float row) {
      float x=i*4.0+0.5;
      return float4(parameterValue(stopData.eval(float2(x,row))),
          parameterValue(stopData.eval(float2(x+1.0,row))),
          parameterValue(stopData.eval(float2(x+2.0,row))),
          parameterValue(stopData.eval(float2(x+3.0,row))));
    }
    float4 stopColor(float i) { return stopVector(i,1.5); }
    float4 polarColor(float i) { return stopVector(i,2.5); }
    // COLOR-004 interpolation space id, stored in stop 0's spare channel.
    float rampSpace() { return parameterValue(stopData.eval(float2(1.5,0.5))); }
    // core::gradient_stop_blend: Linear 0, Smooth 1, Ease In 2, Ease Out 3, Sharp 4,
    // after the midpoint power.
    float stopBlend(float i, float amount) {
      float x=i*4.0+0.5;
      float mode=parameterValue(stopData.eval(float2(x+2.0,0.5)));
      if (mode>3.5) return 0.0;
      float exponent=parameterValue(stopData.eval(float2(x+3.0,0.5)));
      float u=exponent==1.0 ? amount : pow(amount,exponent);
      if (mode>2.5) return 1.0-(1.0-u)*(1.0-u);
      if (mode>1.5) return u*u;
      if (mode>0.5) return u*u*(3.0-2.0*u);
      return u;
    }
    float4 ramp(float t) {
      if (stopCount<0.5) return float4(0);
      if (t<stopOffset(0)) return stopColor(0);
      float low=0.0, high=stopCount;
      for (int i=0;i<9;i++) {
        if (low<high) {
          float middle=floor((low+high)*0.5);
          if (t>=stopOffset(middle)) low=middle+1.0; else high=middle;
        }
      }
      float lower=max(0.0,low-1.0);
      if (lower>=stopCount-1.0) return stopColor(lower);
      float upper=lower+1.0;
      float span=stopOffset(upper)-stopOffset(lower);
      if (span<=0.0) return stopColor(upper);
      float amount=clamp((t-stopOffset(lower))/span,0.0,1.0);
      float4 a=stopColor(lower), b=stopColor(upper);
      if (amount<=0.0 || (a.r==b.r && a.g==b.g && a.b==b.b && a.a==b.a && polarColor(lower).w==0.0)) return a;
      if (amount>=1.0) return b;
      amount=stopBlend(upper,amount);
      if (amount<=0.0) return a;
      float alpha=mix(a.a,b.a,amount);
      if (alpha<=0.0) return float4(0);
      if (a.a<=0.0) return float4(b.rgb*amount,alpha);
      if (b.a<=0.0) return float4(a.rgb*(1.0-amount),alpha);
      float weight=amount*b.a/alpha;
      float4 p=polarColor(lower), q=polarColor(upper);
      float space=rampSpace();
      float3 rgb;
      if (space<0.5) {
        rgb=rampLinearRgb(float3(mix(p.xy,q.xy,weight),p.z+p.w*weight));
      } else if (space<1.5) {
        rgb=rampOklabRgb(mix(p.xyz,q.xyz,weight));
      } else if (space<2.5) {
        rgb=rampLabRgb(mix(p.xyz,q.xyz,weight));
      } else if (space<3.5) {
        // CIELCH: coverage-weighted L/C, hue along the shortest route.
        float2 lc=mix(p.xy,q.xy,weight);
        float angle=(p.z+p.w*amount)*0.017453292519943295;
        rgb=rampLabRgb(float3(lc.x,lc.y*cos(angle),lc.y*sin(angle)));
      } else if (space<4.5) {
        float3 encoded=mix(p.xyz,q.xyz,weight);
        rgb=float3(srgbDecode(encoded.x),srgbDecode(encoded.y),srgbDecode(encoded.z));
      } else {
        rgb=mix(p.xyz,q.xyz,weight);
      }
      return float4(rgb*alpha,alpha);
    }
  )";
}

bool set_gradient_ramp_uniforms(SkRuntimeShaderBuilder& builder,
                               const std::vector<core::GradientStop>& stops,
                               core::BlendColorSpace space = core::BlendColorSpace::oklch,
                               bool longest_hue_route = false, const core::GradientRampWindow& window = {}) {
  if(stops.empty() || stops.size()>256U) return false;
  const double scale = std::isfinite(window.scale) && window.scale > 0.0 ? window.scale : 1.0;
  const double turn = std::isfinite(window.offset) ? window.offset - 2.0 * std::floor(window.offset / 2.0) : 0.0;
  builder.uniform("rampWindow")=std::array<float,3>{static_cast<float>(1.0/scale),
      static_cast<float>(std::isfinite(window.pivot) ? window.pivot : 0.0),static_cast<float>(turn)};
  auto& cache=gradient_ramp_cache();
  std::uint64_t cmyk_identity=0;  // CMYK converter and named-ink alternates.
  for(const auto& stop:stops) cmyk_identity=cmyk_identity*31+core::color_context_identity(stop.color);
  builder.uniform("stopCount")=static_cast<float>(stops.size());
  for(const auto& entry:cache.entries) if(entry.shader && entry.values==stops && entry.cmyk_identity==cmyk_identity &&
      entry.space==space && entry.longest_hue_route==longest_hue_route) {
    builder.child("stopData")=entry.shader; return true;
  }
  std::vector<const core::GradientStop*> ordered;
  ordered.reserve(stops.size());
  for (const auto& stop : stops) ordered.push_back(&stop);
  std::ranges::sort(ordered, [](const auto* left, const auto* right) {
    if (left->offset != right->offset) return left->offset < right->offset;
    return left->id.text() < right->id.text();
  });
  const std::size_t count=ordered.size();
  std::vector<std::array<float,4>> data(count*3U);
  const auto route = longest_hue_route ? core::ColorHueRoute::longest : core::ColorHueRoute::shortest;
  for (std::size_t index = 0; index < count; ++index) {
    // Row 0: offset, the ramp's color space (stop 0), the stop's interpolation and
    // its midpoint exponent (core::gradient_stop_blend).
    data[index]={static_cast<float>(ordered[index]->offset),index==0 ? static_cast<float>(space) : 0.0F,
        static_cast<float>(ordered[index]->interpolation),
        static_cast<float>(core::gradient_midpoint_exponent(ordered[index]->midpoint))};
    const auto linear = core::color_in_space(ordered[index]->color, core::ColorSpace::linear_srgb);
    const auto polar = core::animation_oklch(ordered[index]->color);
    const auto next = index + 1U < count
        ? core::animation_oklch(ordered[index + 1U]->color) : polar;
    // Neutral stops inherit the chromatic neighbor's hue, as in animation.
    const bool gray = polar.chroma < 1e-6, next_gray = next.chroma < 1e-6;
    data[count+index]={static_cast<float>(linear.red*linear.alpha),
        static_cast<float>(linear.green*linear.alpha),static_cast<float>(linear.blue*linear.alpha),
        static_cast<float>(linear.alpha)};
    data[count*2U+index]={static_cast<float>(polar.lightness),static_cast<float>(polar.chroma),
        static_cast<float>(gray ? next.hue : polar.hue),static_cast<float>(gray || next_gray ? 0.0 :
        core::color_hue_delta(polar.hue,next.hue,route))};
    if (space != core::BlendColorSpace::oklch) {
      // Other spaces pack BlendColorInterpolator coordinates; CIELCH also packs
      // its selected hue delta, with neutral stops taking the neighbor's hue.
      const auto c = core::blend_color_coordinates(ordered[index]->color, space);
      float delta = 0;
      auto hue = c[2];
      if (space == core::BlendColorSpace::lch && index + 1U < count) {
        const auto n = core::blend_color_coordinates(ordered[index + 1U]->color, space);
        const bool neutral = c[1] < 1e-4 || c[3] == 0.0, next_neutral = n[1] < 1e-4 || n[3] == 0.0;
        if (neutral) hue = n[2];
        if (!neutral && !next_neutral) delta = static_cast<float>(core::color_hue_delta(c[2], n[2], route));
      }
      data[count*2U+index]={static_cast<float>(c[0]),static_cast<float>(c[1]),static_cast<float>(hue),delta};
    }
  }
  auto shader=parameter_texture_shader(data,static_cast<int>(count),3);
  if(!shader) return false;
  cache.entries[cache.next++%cache.entries.size()]={stops,shader,cmyk_identity,space,longest_hue_route};
  builder.child("stopData")=std::move(shader);
  return true;
}
