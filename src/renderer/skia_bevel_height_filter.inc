// Relief is data: filter decoded heights and repack after every reduction.
// Filtering the split F16 channels themselves loses shallow slopes at carries.
constexpr const char* kBevelHeightEncoding=R"(
  float decodeHeight(float2 value) {return (value.r+value.g/1024)*8-4;}
  float4 encodeHeight(float h) {
    float encoded=(h+4)*128,coarse=floor(encoded);
    return float4(coarse/1024,encoded-coarse,0,1);
  }
)";
constexpr int kBevelHeightLevels=12;
struct BevelHeightPyramid final {
  std::array<sk_sp<SkImage>,kBevelHeightLevels> images;
  int last{};

  void bind(SkRuntimeShaderBuilder& builder) const {
    builder.uniform("heightLastLevel")=last;
    for(int level=0;level<kBevelHeightLevels;++level)
      builder.child("heightMip"+std::to_string(level))=images[level]
          ? images[level]->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{})
          : SkShaders::Color(SK_ColorBLACK);
  }
};
std::optional<BevelHeightPyramid> bevel_height_pyramid(SkSurface& factory,
    sk_sp<SkImage> input,float maximum_step,SceneDrawMetrics& metrics) {
  if(!input) return {};
  static const auto runtime=effect_field_runtime((std::string(kBevelHeightEncoding)+R"(
    uniform shader heights;
    float reductionWeight(int i) {
      i=i<4 ? i : 7-i;return i==0 ? 1 : i==1 ? 7 : i==2 ? 21 : 35;
    }
    float4 main(float2 p) {
      float h=0;
      // Overlapping binomial footprints cover every source texel. Merely moving
      // a fixed set of point samples apart repeats sharp relief as visible bands.
      // Eight taps suppress the grid harmonics that a sharp profile exposes.
      for(int y=0;y<8;++y) for(int x=0;x<8;++x) {
        float wx=reductionWeight(x),wy=reductionWeight(y);
        h+=decodeHeight(heights.eval(p*2+float2(x,y)-3.5).rg)*(wx*wy);
      }
      return encodeHeight(h/16384);
    }
  )").c_str());
  if(!runtime) return {};
  BevelHeightPyramid result;result.images[0]=std::move(input);
  const float footprint=std::sqrt((12*maximum_step*maximum_step+7)/13);
  const int last=std::min(kBevelHeightLevels-1,int(std::ceil(std::log2(std::max(1.f,footprint)))));
  for(int level=1;level<=last;++level) {
    const auto& previous=result.images[level-1];
    if(previous->width()==1 && previous->height()==1) break;
    const int width=std::max(1,previous->width()/2),height=std::max(1,previous->height()/2);
    auto surface=factory.makeSurface(working_surface_info(width,height));
    if(!surface) return {};
    ++metrics.effect_surface_allocations;
    metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,
        std::size_t(width)*std::size_t(height)*working_surface_bytes_per_pixel());
    SkRuntimeShaderBuilder builder(runtime);
    builder.child("heights")=previous->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());
    if(!paint.getShader()) return {};
    surface->getCanvas()->drawPaint(paint);++metrics.draw_calls;
    result.images[level]=surface->makeImageSnapshot();
    if(!result.images[level]) return {};
    result.last=level;
  }
  return result;
}
const std::string& bevel_height_sampling_source() {
  static const std::string source=[] {
    std::string text=kBevelHeightEncoding;
    text+="uniform float heightUnit; uniform int heightLastLevel;\n";
    for(int level=0;level<kBevelHeightLevels;++level)
      text+="uniform shader heightMip"+std::to_string(level)+";\n";
    text+="float heightSample(float2 p,int level) {\n";
    for(int level=0;level<kBevelHeightLevels;++level)
      text+="if(level=="+std::to_string(level)+") return decodeHeight(heightMip"+
          std::to_string(level)+".eval(p).rg);\n";
    text+=R"(
      return 0;
    }
    float4 cubicWeights(float t) {
      float u=1-t;
      return float4(u*u*u,4-6*t*t+3*t*t*t,1+3*t+3*t*t-3*t*t*t,t*t*t)/6;
    }
    void quinticWeights(float t,out float weights[6],out float derivatives[6]) {
      // Positive basis recurrence avoids cancellation near a texel boundary.
      float4 c=cubicWeights(t);float q[7];q[0]=0;q[6]=0;
      q[1]=(1-t)*c.x/4;q[2]=((2-t)*c.y+(3+t)*c.x)/4;
      q[3]=((3-t)*c.z+(2+t)*c.y)/4;q[4]=((4-t)*c.w+(1+t)*c.z)/4;q[5]=t*c.w/4;
      for(int i=0;i<6;++i) {
        float index=float(i);
        weights[i]=((index+1-t)*q[i+1]+(5-index+t)*q[i])/5;
        derivatives[i]=q[i]-q[i+1];
      }
    }
    float2 heightGradient(float2 p,int level) {
      float size=exp2(float(level));float2 q=p*gridScale/size-.5;
      float2 cell=floor(q)+.5,f=fract(q);
      float wx[6],wy[6],dx[6],dy[6];
      quinticWeights(f.x,wx,dx);quinticWeights(f.y,wy,dy);
      // Differentiate the continuous reconstruction, not bilinear cell slopes.
      // Subtracting a common height keeps a flat face's gradient exactly zero.
      float center=heightSample(cell,level);float2 gradient=float2(0);
      for(int y=0;y<6;++y) for(int x=0;x<6;++x)
        gradient+=(heightSample(cell+float2(x-2,y-2),level)-center)*float2(dx[x]*wy[y],wx[x]*dy[y]);
      return gradient*(heightUnit*gridScale/size);
    }
    float2 filteredHeightGradient(float2 p,float step) {
      float variance=step*step*gridScale*gridScale;
      // Reduction contributes 7*(size^2-1)/12 variance; quintic reconstruction
      // adds size^2/2. Keep the same Soften width and blend in variance space.
      float footprint=max(1.0,sqrt((12*variance+7)/13));
      float lod=min(log2(footprint),float(heightLastLevel));int level=int(floor(lod));
      float2 gradient=heightGradient(p,level);
      if(level<heightLastLevel) {
        float size=exp2(float(level));
        float weight=clamp(((12*variance+7)/(13*size*size)-1)/3,0,1);
        gradient=mix(gradient,heightGradient(p,level+1),weight);
      }
      return gradient;
    }
    )";
    return text;
  }();
  return source;
}
