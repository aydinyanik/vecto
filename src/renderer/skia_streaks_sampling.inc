// Rotate once, then reduce only along the beam. The pyramid occupies less than
// twice its base image and does not smear narrow highlights across the beam.
// Seven color/length pairs leave sampler room for the HDR destination blend.
constexpr int kStreakLevels=7;
struct StreakPyramid {
  std::array<sk_sp<SkImage>,kStreakLevels> images;
  std::array<sk_sp<SkImage>,kStreakLevels> lengths;
  SkPoint direction{},offset{};
  SkRect source;
  int last{};
};
std::optional<StreakPyramid> streak_pyramid(SkSurface& factory,const sk_sp<SkImage>& input,
    const sk_sp<SkImage>& lengths,SkRect source,double angle,double length,int taps,SceneDrawMetrics& metrics) {
  StreakPyramid result;const float c=float(std::cos(angle)),s=float(std::sin(angle));
  const float w=source.width(),h=source.height();
  const float minX=c*source.left()+s*source.top()+std::min(0.f,c*w)+std::min(0.f,s*h);
  const float minY=-s*source.left()+c*source.top()+std::min(0.f,-s*w)+std::min(0.f,c*h);
  result.direction={c,s};result.offset={2-minX,2-minY};
  int width=int(std::ceil(std::abs(c)*w+std::abs(s)*h))+4;
  const int height=int(std::ceil(std::abs(s)*w+std::abs(c)*h))+4;
  result.source=SkRect::MakeXYWH(minX-2,minY-2,float(width),float(height));
  const auto allocate=[&](int x) {
    auto surface=factory.makeSurface(working_surface_info(x,height));
    if(surface) {++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(x)*std::size_t(height)*working_surface_bytes_per_pixel());}
    return surface;
  };
  SkMatrix matrix;matrix.setAll(c,s,result.offset.x(),-s,c,result.offset.y(),0,0,1);
  for(int channel=0;channel<2;++channel) {
    auto surface=allocate(width);if(!surface) return {};
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);surface->getCanvas()->concat(matrix);
    surface->getCanvas()->drawImage(channel?lengths:input,0,0,SkSamplingOptions(SkFilterMode::kLinear));++metrics.draw_calls;
    (channel?result.lengths:result.images)[0]=surface->makeImageSnapshot();
  }
  result.last=int(std::ceil(std::log2(std::clamp(std::min(length,double(width))/taps,1.,double(1<<(kStreakLevels-1))))));
  for(int level=1;level<=result.last;++level) {
    width=(width+1)/2;
    for(auto* images:{&result.images,&result.lengths}) {
      auto surface=allocate(width);if(!surface) return {};
      SkMatrix half;half.setScale(.5f,1);
      SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
      paint.setShader((*images)[level-1]->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear),&half));
      surface->getCanvas()->drawPaint(paint);++metrics.draw_calls;(*images)[level]=surface->makeImageSnapshot();
    }
  }
  return result;
}
const std::string& streak_sampling_source() {
  static const std::string source=[] {
    std::string text="uniform float2 direction; uniform float2 offset; uniform int lastLevel;";
    for(int i=0;i<kStreakLevels;++i) {
      text+="uniform shader line"; text+=std::to_string(i); text+="; uniform shader span"; text+=std::to_string(i); text+=";";
    }
    text+="float4 lineLevel(float2 q,int level) {";
    // Plain appends: chained string temporaries trip a GCC stringop-overflow false positive.
    const auto level=[&](const char* name,int i,const char* swizzle) {
      text+="if(level=="; text+=std::to_string(i); text+=") return "; text+=name; text+=std::to_string(i);
      text+=".eval(float2(q.x/"; text+=std::to_string(1<<i); text+=".,q.y))"; text+=swizzle; text+=";";
    };
    for(int i=0;i<kStreakLevels;++i) level("line",i,"");
    text+="return float4(0);} float2 spanLevel(float2 q,int level) {";
    for(int i=0;i<kStreakLevels;++i) level("span",i,".rg");
    return text+R"(return float2(0);}
      float4 lineSample(float2 q,float lod) {
        int level=int(floor(lod));return mix(lineLevel(q,level),lineLevel(q,level<lastLevel?level+1:lastLevel),fract(lod));
      }
      float2 spanSample(float2 q,float lod) {
        int level=int(floor(lod));return mix(spanLevel(q,level),spanLevel(q,level<lastLevel?level+1:lastLevel),fract(lod));
      }
    )";
  }();return source;
}
