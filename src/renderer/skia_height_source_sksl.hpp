#pragma once

namespace vecto::renderer {
// The texture-map Source Channel (core::NormalMapSource order: Luma, Alpha, Red, Green,
// Blue, Hue, Saturation, Lightness, Value) of one premultiplied working-space pixel, with
// Normal Map's decoding: transparent black reads zero and brighter is higher. Prefix it
// with kLightAlphaSksl and kColorAdjustmentMath.
inline constexpr char kHeightSourceSksl[] = R"(
  float heightSource(float4 color, int source) {
    if (source == 1) return color.a;
    float3 rgb = clamp(lightStraight(color), 0, 1);
    if (source == 0) return dot(rgb, float3(.2126, .7152, .0722));
    if (source == 2) return rgb.r;
    if (source == 3) return rgb.g;
    if (source == 4) return rgb.b;
    float3 encoded = float3(encode(rgb.r), encode(rgb.g), encode(rgb.b));
    float maximum = max(encoded.r, max(encoded.g, encoded.b));
    if (source == 8) return maximum;
    if (source == 6) return maximum > 0 ? (maximum - min(encoded.r, min(encoded.g, encoded.b))) / maximum : 0;
    float3 hsl = extract_hsl(encoded);
    return source == 5 ? hsl.x : hsl.z;
  }
)";
}  // namespace vecto::renderer
