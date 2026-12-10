// One bounded GPU pass. Derived components are scalar data; channel arithmetic
// is straight linear RGBA. Re-associate
// with the resulting alpha once. Only numeric amounts sample spatial fields.
sk_sp<SkShader> channel_shuffle_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, const sk_sp<SkImage>& input) {
  static const auto runtime = effect_field_runtime((std::string(kLightAlphaSksl) + kColorAdjustmentMath + R"(
    uniform shader image;
    uniform shader redAmount; uniform shader greenAmount;
    uniform shader blueAmount; uniform shader alphaAmount;
    uniform int operation;
    uniform int redSource; uniform int greenSource; uniform int blueSource; uniform int alphaSource;
    uniform float4 domain;
    bool needsColor(int source) { return source >= 4 && source <= 8; }
    float sourceValue(float4 rgba, float4 color, int source) {
      if (source == 0) return rgba.r;
      if (source == 1) return rgba.g;
      if (source == 2) return rgba.b;
      if (source == 3) return rgba.a;
      if (source == 4) return color.x;
      if (source == 5) return color.y;
      if (source == 6) return color.z;
      if (source == 7) return color.w > 0 ? clamp(2*(color.w-color.z)/color.w,0,1) : 0;
      if (source == 8) return color.w;
      if (source == 9) return dot(rgba.rgb,float3(.2126,.7152,.0722));
      if (source == 11) return .5;
      return source == 12 ? 1 : 0;
    }
    // Defined UNORM8 bit operations, independent of the working surface depth.
    // Arithmetic bit extraction also works on the runtime effect's ES2 backend.
    float logical(float a, float b) {
      a = floor(clamp(a, 0, 1)*255+.5); b = floor(clamp(b, 0, 1)*255+.5);
      float result = 0, weight = 1;
      for (int i = 0; i < 8; ++i) {
        float x = mod(a, 2), y = mod(b, 2);
        float bit = operation == 3 ? x*y : operation == 4 ? max(x,y) : abs(x-y);
        result += weight*bit; weight *= 2; a = floor(a*.5); b = floor(b*.5);
      }
      return result/255;
    }
    float applyOperation(float a, float b) {
      if (operation == 0) return b;
      if (operation == 1) return a+b;
      if (operation == 2) return a-b;
      if (operation <= 5) return logical(a,b);
      if (operation == 6) return a*b;
      if (operation == 7) return b == 0 ? 0 : a/b;
      if (operation == 8) return max(a,b);
      if (operation == 9) return min(a,b);
      if (operation == 10) return 1-b;
      if (operation == 11) return 1;
      if (operation == 12) return 0;
      if (operation == 13) return abs(a-b);
      return a+b-.5;
    }
    float channel(float4 rgba, float4 color, float original, int source, float amount) {
      if (source == 13 || amount <= 0) return original;
      float result = applyOperation(original, sourceValue(rgba,color,source));
      return mix(original, result, clamp(amount,0,1));
    }
    half4 main(float2 p) {
      float4 original = float4(image.eval(p));
      // Bounds include preceding FX and exclude allocation padding/later FX.
      if (p.x < domain.x || p.y < domain.y || p.x >= domain.z || p.y >= domain.w) return half4(original);
      float4 rgba = float4(lightStraight(original), original.a);
      // Zero-alpha light keeps its weight unless the alpha channel assigns more coverage.
      float light = original.a > 0 ? 0.0 : lightWeight(original);
      float4 color = float4(0);
      if (needsColor(redSource) || needsColor(greenSource) || needsColor(blueSource) || needsColor(alphaSource)) {
        float3 bounded = clamp(rgba.rgb,0,1);
        float3 encoded = float3(encode(bounded.r),encode(bounded.g),encode(bounded.b));
        color = float4(extract_hsl(encoded),max(encoded.r,max(encoded.g,encoded.b)));
      }
      float4 result = float4(channel(rgba,color,rgba.r,redSource,redAmount.eval(p).r),
          channel(rgba,color,rgba.g,greenSource,greenAmount.eval(p).r),
          channel(rgba,color,rgba.b,blueSource,blueAmount.eval(p).r),
          channel(rgba,color,rgba.a,alphaSource,alphaAmount.eval(p).r));
      result.a = clamp(result.a,0,1);
      return half4(clamp(result.rgb*max(result.a,light),-65504,65504),result.a);
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  const auto& value = effect.channel_shuffle;
  const auto bind = [&](const char* child, const char* property, double base) {
    auto shader = effect_parameter(effect, property, base, bounds, scale);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  if (!bind("redAmount", "channel_shuffle.red_amount", value.red_amount) ||
      !bind("greenAmount", "channel_shuffle.green_amount", value.green_amount) ||
      !bind("blueAmount", "channel_shuffle.blue_amount", value.blue_amount) ||
      !bind("alphaAmount", "channel_shuffle.alpha_amount", value.alpha_amount)) return nullptr;
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  builder.uniform("operation") = int(value.operation);
  builder.uniform("redSource") = int(value.red_source); builder.uniform("greenSource") = int(value.green_source);
  builder.uniform("blueSource") = int(value.blue_source); builder.uniform("alphaSource") = int(value.alpha_source);
  const auto domain = effect.channel_shuffle_source_bounds.empty() ? source_bounds : effect.channel_shuffle_source_bounds;
  builder.uniform("domain") = SkV4{float((domain.x-bounds.x)*scale), float((domain.y-bounds.y)*scale),
      float((domain.x+domain.width-bounds.x)*scale), float((domain.y+domain.height-bounds.y)*scale)};
  return builder.makeShader();
}
