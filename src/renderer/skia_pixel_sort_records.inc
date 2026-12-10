// Ganesh's Vulkan/D3D12 backends do not expose RGBA_F32 render targets.
// Two adjacent F16 texels carry the high/residual parts of each float record.
// This keeps indices above 2048 exact and avoids half-precision key collisions.
constexpr const char* kPixelSortRecordMath = R"(
  uniform shader data;
  float2 recordPosition(float2 p) { return float2(floor(p.x*.5)+.5,p.y); }
  float4 loadRecord(float2 q) {
    float2 p = float2(floor(q.x)*2+.5,q.y);
    return float4(data.eval(p))+float4(data.eval(p+float2(1,0)));
  }
  float4 saveRecord(float4 value, float x) {
    float4 unit = exp2(max(floor(log2(max(abs(value),float4(.000000059604644775390625))))-10,float4(-24)));
    float4 high = floor(value/unit)*unit;
    return mod(floor(x),2) == 0 ? high : value-high;
  }
)";
