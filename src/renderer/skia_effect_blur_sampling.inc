// Integrate each wide-kernel sample over a prefiltered footprint. Point samples
// on the original image leave gaps (even at Final quality) and turn hard edges
// into bands. This remains a per-output-pixel Gaussian, not an opacity mask.
constexpr int kFieldBlurMipLevels = 11;
constexpr int kFieldBlurMipInset = 6;
struct FieldBlurPyramid {
  std::array<sk_sp<SkImage>, kFieldBlurMipLevels> images;
  int last{};

  void bind(SkRuntimeEffectBuilder& builder) const {
    const auto shader = [](const sk_sp<SkImage>& image) {
      return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
          SkSamplingOptions(SkFilterMode::kLinear));
    };
    builder.child("image") = shader(images[0]);
    builder.uniform("blurLastLevel") = last;
    for (int level = 1; level < kFieldBlurMipLevels; ++level)
      builder.child("blurMip" + std::to_string(level)) = images[level]
          ? shader(images[level]) : SkShaders::Color(SK_ColorTRANSPARENT);
  }
};

std::optional<FieldBlurPyramid> field_blur_pyramid(SkSurface& factory,
    const sk_sp<SkImage>& input, double maximum_radius, int taps, SceneDrawMetrics& metrics,
    bool aperture_cells = false) {
  if (!input) return {};
  FieldBlurPyramid result; result.images[0] = input;
  const double footprint = std::clamp((aperture_cells ? 2. : 3.) * maximum_radius / taps,
      1., double(1 << (kFieldBlurMipLevels - 1)));
  result.last = int(std::ceil(std::log2(footprint)));
  // Geometrically smaller, GPU-only images bound working storage. The inset
  // retains blur tails outside the input, particularly for clipped inner effects.
  for (int level = 1; level <= result.last; ++level) {
    const int divisor = 1 << level;
    const int width = (input->width() + divisor - 1) / divisor + 2 * kFieldBlurMipInset;
    const int height = (input->height() + divisor - 1) / divisor + 2 * kFieldBlurMipInset;
    auto surface = factory.makeSurface(working_surface_info(width, height));
    if (!surface) return {};
    ++metrics.effect_surface_allocations;
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    SkMatrix matrix;
    const float translation = float(kFieldBlurMipInset) * (level == 1 ? 1.f : .5f);
    matrix.setScaleTranslate(.5f, .5f, translation, translation);
    SkPaint paint;
    paint.setShader(result.images[level - 1]->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear), &matrix));
    if (!paint.getShader()) return {};
    if (!aperture_cells) paint.setImageFilter(SkImageFilters::Blur(1.f, 1.f, SkTileMode::kDecal, nullptr));
    surface->getCanvas()->drawRect(SkRect::MakeWH(float(width), float(height)), paint);
    ++metrics.draw_calls;
    result.images[level] = surface->makeImageSnapshot();
    if (!result.images[level]) return {};
  }
  return result;
}

const std::string& field_blur_sampling_source() {
  static const std::string source = [] {
    std::string text = "uniform shader image; uniform int blurLastLevel;\n";
    for (int level = 1; level < kFieldBlurMipLevels; ++level)
      text += "uniform shader blurMip" + std::to_string(level) + ";\n";
    text += "half4 blur_level(float2 p, int level) { if(level<=0) return image.eval(p);\n";
    for (int level = 1; level < kFieldBlurMipLevels; ++level)
      text += "if(level==" + std::to_string(level) + ") return blurMip" + std::to_string(level) +
          ".eval(p/" + std::to_string(1 << level) + ".0+float2(" + std::to_string(kFieldBlurMipInset) + "));\n";
    text += R"(
      return half4(0);
    }
    half4 variable_gaussian(float2 p, float radius, int taps) {
      if(radius<.001) return image.eval(p);
      float lod=min(log2(max(1.0,3.0*radius/float(taps))),float(blurLastLevel));
      int level=int(floor(lod)); float fraction=fract(lod); float size=exp2(float(level));
      // Each reduction adds a 2x2 average and a one-texel Gaussian. Account for
      // that variance plus linear reconstruction, so prefiltering does not
      // simply inflate the requested radius. Interpolating levels is continuous.
      float variance=(mix(size*size,4.0*size*size,fraction)-1.0)*(19.0/12.0);
      float residual=sqrt(max(radius*radius-variance,0.0));
      float4 total=float4(0); float weight=0;
      for(int y=0;y<16;++y) for(int x=0;x<16;++x) if(x<taps && y<taps) {
        float2 v=((float2(x,y)+.5)/float(taps)*2-1)*3;
        float w=exp(-.5*dot(v,v)); float2 q=p+v*residual;
        half4 sampleColor=blur_level(q,level);
        if(fraction>0) sampleColor=mix(sampleColor,blur_level(q,level+1),half(fraction));
        total+=float4(sampleColor)*w; weight+=w;
      }
      return half4(total/max(weight,1e-6));
    }
    )";
    return text;
  }();
  return source;
}
