// Color shaders return half values even when their input texture contains
// floats. Preserve scalar data across that boundary, then interpolate in float.
std::array<float,4> contour_scalar_texel(double value) {
  const double scaled=std::clamp(value,0.,1.)*1024,high=std::floor(scaled);
  return {float(high/1024),float(scaled-high),0,1};
}
struct ContourField {
  sk_sp<SkShader> grid;
  SkV4 transform;
  SkV2 range;
};
ContourField contour_field(const core::EvaluatedEffect& effect,std::string_view property,
    double base,core::Rect bounds,double scale,double multiplier=1) {
  ContourField result{SkShaders::Color(SK_ColorBLACK),{0,0,0,0},{float(base*multiplier),0}};
  for(const auto& map:effect.parameter_maps) if(map.property==property && map.pixels) {
    result.range={float(map.minimum*multiplier),float((map.maximum-map.minimum)*multiplier)};
    if(map.minimum==map.maximum) break;
    std::vector<std::array<float,4>> pixels(map.pixels->size());
    for(std::size_t i=0;i<pixels.size();++i) pixels[i]=contour_scalar_texel((*map.pixels)[i]);
    const auto info=SkImageInfo::Make(int(map.width),int(map.height),kRGBA_F32_SkColorType,kPremul_SkAlphaType);
    const auto image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
    if(!image) return {};
    result.grid=image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
    result.transform={float(map.width/(map.bounds.width*scale)),float(map.height/(map.bounds.height*scale)),
        float((bounds.x-map.bounds.x)*map.width/map.bounds.width),
        float((bounds.y-map.bounds.y)*map.height/map.bounds.height)};
    break;
  }
  return result;
}
constexpr const char* kContourFieldSampling=R"(
  uniform shader spacingMap; uniform shader offsetMap; uniform shader widthMap;
  uniform float4 spacingTransform; uniform float4 offsetTransform; uniform float4 widthTransform;
  uniform float2 spacingRange; uniform float2 offsetRange; uniform float2 widthRange;
  float contourScalar(float4 data) {return data.r+data.g/1024;}
  float fieldSample(float2 p,int index) {
    if(index==0) return contourScalar(float4(spacingMap.eval(p)));
    if(index==1) return contourScalar(float4(offsetMap.eval(p)));
    return contourScalar(float4(widthMap.eval(p)));
  }
  float contourField(float2 p,int index,float4 transform,float2 range) {
    if(range.y==0) return range.x;
    float2 q=p*transform.xy+transform.zw-.5,cell=floor(q)+.5,t=fract(q);
    float a=fieldSample(cell,index),b=fieldSample(cell+float2(1,0),index);
    float c=fieldSample(cell+float2(1),index),d=fieldSample(cell+float2(0,1),index);
    return range.x+range.y*mix(mix(a,b,t.x),mix(d,c,t.x),t.y);
  }
)";
