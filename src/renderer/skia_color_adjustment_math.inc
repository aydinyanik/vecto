// Shared analytic color math for uniform color filters and spatial FX shaders.
constexpr const char* kColorAdjustmentMath = R"(
float encode(float x) { return x<=.0031308 ? x*12.92 : 1.055*pow(x,1.0/2.4)-.055; }
float decode(float x) { return x<=.04045 ? x/12.92 : pow((x+.055)/1.055,2.4); }
float hue_channel(float h, float s, float l, float offset) {
  float k=mod(h*12.0+offset,12.0);
  return l-s*min(l,1.0-l)*max(-1.0,min(min(k-3.0,9.0-k),1.0));
}
float3 extract_hsl(float3 c) {
  float hi=max(c.r,max(c.g,c.b)), lo=min(c.r,min(c.g,c.b));
  float delta=hi-lo, l=(hi+lo)*.5, h=0.0, s=0.0;
  if(delta>0.0) {
    s=delta/(1.0-abs(2.0*l-1.0));
    h=(hi==c.r ? (c.g-c.b)/delta : hi==c.g ? (c.b-c.r)/delta+2.0 : (c.r-c.g)/delta+4.0)/6.0;
  }
  return float3(fract(h),s,l);
}
float3 adjust_hsl(float3 c, float3 hsl, float colorize) {
  float3 source=extract_hsl(c);
  float h=fract(colorize>.5 ? hsl.x : source.x+hsl.x);
  float s=clamp(colorize>.5 ? hsl.y : source.y*(1.0+hsl.y),0.0,1.0);
  float l=clamp(source.z+hsl.z,0.0,1.0);
  return float3(hue_channel(h,s,l,0),hue_channel(h,s,l,8),hue_channel(h,s,l,4));
}
float3 adjust_bcg(float3 c, float3 bcg) {
  c=(c+bcg.x-.5)*bcg.y+.5;
  return sign(c)*pow(abs(c),float3(bcg.z));
}
)";
