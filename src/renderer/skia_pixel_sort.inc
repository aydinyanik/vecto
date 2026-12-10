#include "skia_pixel_sort_analysis.inc"
#include "skia_pixel_sort_records.inc"

sk_sp<SkShader> pixel_sort_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto phase = effect_field_runtime((std::string(kPixelSortRecordMath)+pixel_sort_analysis_source()+R"(
    uniform int integrate;
    float4 main(float2 destination) {
      float2 q = recordPosition(destination);
      float2 p = toImage(q);
      float key = analysisValue(p,metric);
      // Monotonic compression keeps extreme straight HDR/detail keys representable.
      if (abs(key) > 1) key = sign(key)*(1+log2(abs(key)));
      if (direction == 1 || (direction == 2 && mod(floor(q.y),2) == 1)) key = -key;
      return saveRecord(float4(intervalStep(q)*(integrate != 0 ? 1 : floor(q.x)+1),key,0,sortable(q,p)),destination.x);
    }
  )").c_str());
  static const auto accumulate = effect_field_runtime((std::string(kPixelSortRecordMath)+R"(
    uniform float jump;
    float4 main(float2 p) {
      float2 q = recordPosition(p);
      float4 value = loadRecord(q);
      if (q.x >= jump) value.r += loadRecord(q-float2(jump,0)).r;
      return saveRecord(value,p.x);
    }
  )").c_str());
  static const auto initialize = effect_field_runtime((std::string(kPixelSortRecordMath)+pixel_sort_analysis_source()+R"(
    bool startsInterval(float2 q) {
      float2 previous = q-float2(1,0);
      float4 value = loadRecord(q), before = loadRecord(previous);
      if (q.x < 1 || q.x >= count.x || value.a <= 0 || before.a <= 0) return true;
      float phase = floor(value.r-intervalStep(q)+intervalShift(q)+.00001);
      float previousPhase = floor(before.r-intervalStep(previous)+intervalShift(previous)+.00001);
      return phase != previousPhase || randomValue(floor(q)+float2(37,53)) < ps_restart.eval(toImage(q)).r;
    }
    float4 main(float2 p) {
      float2 q = recordPosition(p);
      bool start = startsInterval(q), end = startsInterval(q+float2(1,0));
      // Raw float data: interval start, stable key, source index, interval end.
      return saveRecord(float4(start ? floor(q.x) : 0,loadRecord(q).g,floor(q.x),end ? floor(q.x) : count.x-1),p.x);
    }
  )").c_str());
  static const auto scan = effect_field_runtime((std::string(kPixelSortRecordMath)+R"(
    uniform float jump; uniform float width;
    float4 main(float2 p) {
      float2 q = recordPosition(p);
      float4 value = loadRecord(q);
      if (q.x >= jump) value.r = max(value.r,loadRecord(q-float2(jump,0)).r);
      if (q.x+jump < width) value.a = min(value.a,loadRecord(q+float2(jump,0)).a);
      return saveRecord(value,p.x);
    }
  )").c_str());
  static const auto sort = effect_field_runtime((std::string(kPixelSortRecordMath)+R"(
    uniform float stride; uniform float block;
    bool less(float4 a, float4 b) {
      if (a.r != b.r) return a.r < b.r;
      if (a.g != b.g) return a.g < b.g;
      return a.b < b.b;
    }
    float4 main(float2 p) {
      float2 q = recordPosition(p);
      float x = floor(q.x);
      bool left = mod(floor(x/stride),2) == 0;
      bool ascending = mod(floor(x/block),2) == 0;
      float4 a = loadRecord(q), b = loadRecord(q+float2(left ? stride : -stride,0));
      return saveRecord(less(a,b) == (left == ascending) ? a : b,p.x);
    }
  )").c_str());
  static const auto composite = effect_field_runtime((std::string(kPixelSortRecordMath)+pixel_sort_analysis_source()+R"(
    float4 main(float2 p) {
      float4 original = image.eval(p);
      float2 q = toAtlas(p), cell = floor(q)+.5;
      float mask = sortable(q,p);
      float4 record = loadRecord(cell);
      float weight = lightWeight(original,.000001);
       if (outputView == 1) return float4(float3(clamp(analysisValue(p,metric),0,1))*weight,original.a);
       if (outputView == 2) return float4(float3(mask)*weight,original.a);
       if (outputView == 3) {
         float3 color = float3(randomValue(float2(record.r,cell.y)),randomValue(float2(record.r+17,cell.y)),randomValue(float2(record.r+53,cell.y)));
        return float4(color*mask*weight,original.a);
      }
      if (mask <= 0 || record.b == floor(q.x) ||
          (record.a-record.r+1)*sampleDistance(q) < ps_minimum_length.eval(p).r) return original;
      float2 source = toImage(float2(record.b+fract(q.x),q.y));
      // A wide band shares ordering but retains its perpendicular subpixel detail.
      // Recheck the actual source so a curved/wide band never fetches excluded pixels.
      if (sortable(toAtlas(source),source) <= 0) return original;
      return mix(original,image.eval(source),clamp(mask*ps_strength.eval(p).r,0,1));
    }
  )").c_str());
  if (!input || !phase || !accumulate || !initialize || !scan || !sort || !composite || scale <= 0) return nullptr;
  const auto& value = effect.pixel_sort;
  if (!effect.pixel_sort_source_bounds.empty()) source_bounds = effect.pixel_sort_source_bounds;
  if (source_bounds.empty()) return nullptr;
  const auto image = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  if (value.output == core::PixelSortOutput::result &&
      (field_support(effect,"pixel_sort.strength",value.strength) <= 0 ||
       field_support(effect,"pixel_sort.length",value.length) <= 0)) return image;
  constexpr double tau = 6.283185307179586;
  const double angle = value.angle*tau/360;
  const SkV2 axis{float(std::cos(angle)),float(std::sin(angle))};
  const SkV4 domain{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale),
      float(source_bounds.width*scale),float(source_bounds.height*scale)};
  const bool linear = value.pattern == core::PixelSortPattern::linear;
  const SkV2 center{domain.x+domain.z*float(linear ? .5 : value.center_x),
      domain.y+domain.w*float(linear ? .5 : value.center_y)};
  SkV2 extent{std::abs(axis.x)*domain.z+std::abs(axis.y)*domain.w,
      std::abs(axis.y)*domain.z+std::abs(axis.x)*domain.w};
  if (!linear) {
    extent.x = std::hypot(std::max(std::abs(center.x-domain.x),std::abs(domain.x+domain.z-center.x)),
        std::max(std::abs(center.y-domain.y),std::abs(domain.y+domain.w-center.y)));
    extent.y = float(tau*extent.x);
  }
  const double along = value.pattern == core::PixelSortPattern::circular ? extent.y : extent.x;
  const double across = value.pattern == core::PixelSortPattern::circular ? extent.x : extent.y;
  const int limit = quality == core::EvaluationQuality::interactive ? 1024 :
      quality == core::EvaluationQuality::final ? 4096 : 2048;
  const double area = double(limit)*limit*.25;
  double w = std::max(1.0,std::ceil(along/(value.sample_size*scale)));
  double h = std::max(1.0,std::ceil(across/(value.band_width*scale)));
  const double reduction = std::max({1.0,w/limit,h/limit,std::sqrt(w*h/area)});
  const int columns = std::max(1,int(std::floor(w/reduction)));
  const int rows = std::max(1,int(std::floor(h/reduction)));
  const int width = int(std::bit_ceil(unsigned(columns)));
  // Power-of-two padding is <2x the atlas budget. Paired F16 records work on both
  // production backends with the same 16-byte record budget as raw F32.
  const auto info = working_info(width*2,rows);
  std::array<sk_sp<SkSurface>,2> surfaces{target.makeSurface(info),target.makeSurface(info)};
  if (!surfaces[0] || !surfaces[1]) return nullptr;
  metrics.effect_surface_allocations += 2;
  sk_sp<SkImage> data;
  int destination = 0;
  const auto pass = [&](const sk_sp<SkShader>& shader) {
    if (!shader) return false;
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
    surfaces[destination]->getCanvas()->drawPaint(paint);
    data = surfaces[destination]->makeImageSnapshot(); destination = 1-destination;
    return bool(data);
  };
  const auto raw = [&] { return data->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kNearest)); };
  const auto bind = [&](SkRuntimeEffectBuilder& builder) {
#define PIXEL_SORT_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, NEUTRAL, SPATIAL, LABEL, TIP) \
    if (SPATIAL) { auto parameter = effect_parameter(effect,"pixel_sort." #MEMBER,value.MEMBER,bounds,scale); \
      if (!parameter) return false; builder.child("ps_" #MEMBER) = std::move(parameter); }
#include "vecto/core/pixel_sort_numbers.inc"
#undef PIXEL_SORT_NUMBER
    builder.child("image") = image;
    builder.child("data") = image;
    builder.uniform("domain") = domain; builder.uniform("center") = center;
    builder.uniform("axis") = axis; builder.uniform("extent") = extent;
    builder.uniform("count") = SkV2{float(columns),float(rows)}; builder.uniform("scale") = float(scale);
    std::uint32_t seed = value.seed; seed ^= seed >> 16; seed *= 0x7feb352dU; seed ^= seed >> 15;
    builder.uniform("seed") = float(seed & 65535U)/65536.f;
    builder.uniform("pattern") = int(value.pattern); builder.uniform("metric") = int(value.metric);
    builder.uniform("thresholdMetric") = int(value.threshold_metric); builder.uniform("direction") = int(value.direction);
    builder.uniform("invertThreshold") = int(value.invert_threshold); builder.uniform("outputView") = int(value.output);
    return true;
  };
  const bool integrate = std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
    return map.property == "pixel_sort.length" || map.property == "pixel_sort.length_variation";
  });
  {
    SkRuntimeEffectBuilder builder(phase);
    if (!bind(builder)) return nullptr;
    builder.uniform("integrate") = int(integrate);
    if (!pass(builder.makeShader())) return nullptr;
  }
  // Integrate inverse local length: changing a Length field changes interval
  // density without accidentally merging adjacent intervals with equal grid IDs.
  if (integrate) for (int jump = 1; jump < width; jump *= 2) {
    SkRuntimeEffectBuilder builder(accumulate); builder.child("data") = raw(); builder.uniform("jump") = float(jump);
    if (!pass(builder.makeShader())) return nullptr;
  }
  {
    SkRuntimeEffectBuilder builder(initialize);
    if (!bind(builder)) return nullptr;
    builder.child("data") = raw();
    if (!pass(builder.makeShader())) return nullptr;
  }
  for (int jump = 1; jump < width; jump *= 2) {
    SkRuntimeEffectBuilder builder(scan); builder.child("data") = raw();
    builder.uniform("jump") = float(jump); builder.uniform("width") = float(width);
    if (!pass(builder.makeShader())) return nullptr;
  }
  for (int block = 2; block <= width; block *= 2) for (int stride = block/2; stride; stride /= 2) {
    SkRuntimeEffectBuilder builder(sort); builder.child("data") = raw();
    builder.uniform("stride") = float(stride); builder.uniform("block") = float(block);
    if (!pass(builder.makeShader())) return nullptr;
  }
  SkRuntimeEffectBuilder builder(composite);
  if (!bind(builder)) return nullptr;
  builder.child("data") = raw(); return builder.makeShader();
}
