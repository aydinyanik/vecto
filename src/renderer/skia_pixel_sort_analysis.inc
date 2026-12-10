// Atlas coordinates: X is the sorting axis, Y the scanline. All image/field
// reads are in stage-raster coordinates. Only scalar keys are display-bounded;
// the compositor transports the original premultiplied HDR pixels unchanged.
const std::string& pixel_sort_analysis_source() {
  static const std::string source = [] {
    std::string text = std::string(kLightAlphaSksl) + kColorAdjustmentMath;
#define PIXEL_SORT_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, NEUTRAL, SPATIAL, LABEL, TIP) \
    if (SPATIAL) text += "uniform shader ps_" #MEMBER ";\n";
#include "vecto/core/pixel_sort_numbers.inc"
#undef PIXEL_SORT_NUMBER
    text += R"(
      uniform shader image;
      uniform float4 domain;
      uniform float2 center; uniform float2 axis; uniform float2 extent;
      uniform float2 count; uniform float scale; uniform float seed;
      uniform int pattern; uniform int metric; uniform int thresholdMetric;
      uniform int direction; uniform int invertThreshold; uniform int outputView;
      const float TAU = 6.28318530718;
      float randomValue(float2 p) {
        float3 q = fract(float3(p.x,p.y,p.x)*.1031+seed);
        q += dot(q,q.yzx+33.33); return fract((q.x+q.y)*q.z);
      }
      float2 perpendicular() { return float2(-axis.y,axis.x); }
      float2 toImage(float2 q) {
        float2 uv = q/count;
        if (pattern == 0) {
          float2 d = (uv-.5)*extent;
          return center+axis*d.x+perpendicular()*d.y;
        }
        float radius = (pattern == 1 ? uv.x : uv.y)*extent.x;
        float theta = (pattern == 1 ? uv.y : uv.x)*TAU;
        return center+radius*(axis*cos(theta)+perpendicular()*sin(theta));
      }
      float2 toAtlas(float2 p) {
        float2 d = p-center;
        if (pattern == 0) return (float2(dot(d,axis),dot(d,perpendicular()))/extent+.5)*count;
        float theta = mod(atan(dot(d,perpendicular()),dot(d,axis))+TAU,TAU)/TAU;
        float radius = length(d)/extent.x;
        return (pattern == 1 ? float2(radius,theta) : float2(theta,radius))*count;
      }
      float sampleDistance(float2 q) {
        if (pattern != 2) return extent.x/(count.x*scale);
        return max(.00001,TAU*(q.y/count.y)*extent.x/(count.x*scale));
      }
      float4 inputAt(float2 p) {
        return image.eval(clamp(p,domain.xy+.5,domain.xy+domain.zw-.5));
      }
      float3 straight(float2 p) {
        return lightStraight(inputAt(p),.000001);
      }
      float luminosity(float2 p) { return dot(straight(p),float3(.2126,.7152,.0722)); }
      float analysisValue(float2 p, int channel) {
        if (channel == 8) return inputAt(p).a;
        float3 c = straight(p);
        if (channel == 0) return dot(c,float3(.2126,.7152,.0722));
        if (channel == 5) return c.r;
        if (channel == 6) return c.g;
        if (channel == 7) return c.b;
        if (channel == 3) {
          float r = max(.25,ps_detail_radius.eval(p).r)*scale;
          float blurred = (luminosity(p+float2(r,0))+luminosity(p-float2(r,0))+
              luminosity(p+float2(0,r))+luminosity(p-float2(0,r))+
              luminosity(p+float2(r,r))+luminosity(p+float2(-r,r))+
              luminosity(p+float2(r,-r))+luminosity(p-float2(r,r)))*.125;
          return abs(dot(c,float3(.2126,.7152,.0722))-blurred)*ps_detail_gain.eval(p).r;
        }
        c = clamp(float3(encode(c.r),encode(c.g),encode(c.b)),0,1);
        float hi = max(c.r,max(c.g,c.b)), lo = min(c.r,min(c.g,c.b));
        if (channel == 4) return hi;
        if (channel == 2) return hi > 0 ? (hi-lo)/hi : 0;
        return fract(extract_hsl(c).x-ps_hue_offset.eval(p).r/360);
      }
      float sortable(float2 q, float2 p) {
        if (q.x < 0 || q.x >= count.x || q.y < 0 || q.y >= count.y ||
            any(lessThan(p,domain.xy)) || any(greaterThanEqual(p,domain.xy+domain.zw)) ||
            lightWeight(inputAt(p),.000001) <= .000001 || ps_strength.eval(p).r <= 0 ||
            ps_length.eval(p).r < sampleDistance(q)) return 0;
        if (pattern != 0) {
          float theta = (pattern == 1 ? q.y/count.y : q.x/count.x)*360;
          if (theta >= ps_angular_span.eval(p).r || length(p-center)/scale < ps_inner_radius.eval(p).r) return 0;
        }
        float a = ps_threshold_low.eval(p).r, b = ps_threshold_high.eval(p).r;
        float low = min(a,b), high = max(a,b), value = analysisValue(p,thresholdMetric);
        float softness = ps_threshold_softness.eval(p).r;
        float mask = value >= low && value <= high ? 1 : 0;
        if (softness > 0) mask = smoothstep(low,low+softness,value)*(1-smoothstep(high-softness,high,value));
        return invertThreshold != 0 ? 1-mask : mask;
      }
      float intervalSize(float2 q, float2 p) {
        float lane = floor(q.y);
        return max(sampleDistance(q),ps_length.eval(p).r*(1-ps_length_variation.eval(p).r*randomValue(float2(lane,7))));
      }
      float intervalStep(float2 q) { return sampleDistance(q)/intervalSize(q,toImage(q)); }
      float intervalShift(float2 q) {
        float2 p = toImage(q);
        return ps_offset.eval(p).r/intervalSize(q,p)+ps_stagger.eval(p).r*randomValue(float2(floor(q.y),19));
      }
    )";
    return text;
  }();
  return source;
}
