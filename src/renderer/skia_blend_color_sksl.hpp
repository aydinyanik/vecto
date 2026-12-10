#pragma once
#include "vecto/core/blend_color_space.hpp"
#include <string>

namespace vecto::renderer::detail {
// Vecto paint shaders carry raw, extended linear RGB on untagged F16 surfaces.
// Specialize each cached program so unused color-space branches compile away.
inline std::string blend_color_sksl(core::BlendColorSpace space, bool longest_hue_route = false) {
  return std::string("const int blendSpace = ") + std::to_string(static_cast<int>(space)) + ";\n" +
      "const bool blendLongestHue = " + (longest_hue_route ? "true;\n" : "false;\n") + R"(
    float blendEncode(float v) {
      return v <= .0031308 ? 12.92*v : 1.055*pow(v, 1.0/2.4)-.055;
    }
    float blendDecode(float v) {
      return v <= .04045 ? v/12.92 : pow((v+.055)/1.055, 2.4);
    }
    float blendLabF(float v) {
      return v > 216.0/24389.0 ? pow(v, 1.0/3.0) : (24389.0/27.0*v+16.0)/116.0;
    }
    float blendLabInverse(float v) {
      return v > 6.0/29.0 ? v*v*v : (116.0*v-16.0)*27.0/24389.0;
    }
    float3 blendToCoordinates(float3 c) {
      if (blendSpace == 5) return c;
      if (blendSpace == 4) return float3(blendEncode(c.r),blendEncode(c.g),blendEncode(c.b));
      float3 lab;
      if (blendSpace == 0 || blendSpace == 1) {
        float3 lms = float3(dot(c,float3(.4122214708,.5363325363,.0514459929)),
            dot(c,float3(.2119034982,.6806995451,.1073969566)),
            dot(c,float3(.0883024619,.2817188376,.6299787005)));
        lms = sign(lms)*pow(abs(lms),float3(1.0/3.0));
        lab = float3(dot(lms,float3(.2104542553,.7936177850,-.0040720468)),
            dot(lms,float3(1.9779984951,-2.4285922050,.4505937099)),
            dot(lms,float3(.0259040371,.7827717662,-.8086757660)));
      } else {
        float3 xyz = float3(dot(c,float3(.436065742824811,.385151468833791,.143078454422642))/.964295676429568,
            dot(c,float3(.222493191756237,.716887053823882,.060619754419882)),
            dot(c,float3(.013923904500943,.097081285665746,.714099358400515))/.825104602510460);
        float3 f = float3(blendLabF(xyz.x),blendLabF(xyz.y),blendLabF(xyz.z));
        lab = float3(116.0*f.y-16.0,500.0*(f.x-f.y),200.0*(f.y-f.z));
      }
      if (blendSpace == 0 || blendSpace == 3) {
        float chroma = length(lab.yz);
        return float3(lab.x,chroma,chroma > 1e-12 ? atan(lab.z,lab.y)*57.29577951308232 : 0.0);
      }
      return lab;
    }
    float3 blendFromCoordinates(float3 v) {
      if (blendSpace == 5) return v;
      if (blendSpace == 4) return float3(blendDecode(v.x),blendDecode(v.y),blendDecode(v.z));
      if (blendSpace == 0 || blendSpace == 3) {
        float hue = v.z*.017453292519943295;
        v = float3(v.x,v.y*cos(hue),v.y*sin(hue));
      }
      if (blendSpace == 0 || blendSpace == 1) {
        float3 lms = float3(v.x+.3963377774*v.y+.2158037573*v.z,
            v.x-.1055613458*v.y-.0638541728*v.z, v.x-.0894841775*v.y-1.2914855480*v.z);
        lms = lms*lms*lms;
        return float3(dot(lms,float3(4.0767416621,-3.3077115913,.2309699292)),
            dot(lms,float3(-1.2684380046,2.6097574011,-.3413193965)),
            dot(lms,float3(-.0041960863,-.7034186147,1.7076147010)));
      }
      float fy = (v.x+16.0)/116.0;
      float3 xyz = float3(.964295676429568*blendLabInverse(fy+v.y/500.0),
          blendLabInverse(fy),.825104602510460*blendLabInverse(fy-v.z/200.0));
      return float3(dot(xyz,float3(3.13413595699587,-1.61738633216125,-.490661946008353)),
          dot(xyz,float3(-.97879550291209,1.91625456725952,.0334427311613195)),
          dot(xyz,float3(.0719553798841168,-.228976826415833,1.40538605832413)));
    }
    float4 blendPrepared(float4 a, float4 b, float t) {
      float alpha = mix(a.a,b.a,t);
      float3 v = alpha > 0.0 ? mix(a.xyz*a.a,b.xyz*b.a,t)/alpha : float3(0);
      if (blendSpace == 0 || blendSpace == 3) v.z = mix(a.z,b.z,t);
      return float4(blendFromCoordinates(v)*alpha,alpha);
    }
    // Color Spline: cubic Hermite in alpha-weighted coordinates (polar hue
    // unweighted) with per-segment tangents. Mirrors
    // core::BlendColorInterpolator::sample(t, spline).
    float4 blendSplineVariables(float4 c) {
      bool polar = blendSpace == 0 || blendSpace == 3;
      return float4(c.xy*c.a, polar ? c.z : c.z*c.a, c.a);
    }
    float4 blendPreparedSpline(float4 a, float4 b, float4 tangentA, float4 tangentB, float t) {
      float t2 = t*t;
      float t3 = t2*t;
      float4 curve = (2.0*t3-3.0*t2+1.0)*blendSplineVariables(a) + (t3-2.0*t2+t)*tangentA +
          (-2.0*t3+3.0*t2)*blendSplineVariables(b) + (t3-t2)*tangentB;
      float alpha = clamp(curve.w,0.0,1.0);
      bool polar = blendSpace == 0 || blendSpace == 3;
      float3 v = alpha > 0.0 ? curve.xyz/alpha : float3(0);
      if (polar) {
        v.z = curve.z;
        v.y = max(v.y,0.0);
      }
      return float4(blendFromCoordinates(v)*alpha,alpha);
    }
    float4 blendColors(float4 a, float4 b, float t) {
      if (t <= 0.0) return a;
      if (t >= 1.0) return b;
      if (blendSpace == 5) return mix(a,b,t);
      a.rgb = blendToCoordinates(a.a > 0.0 ? a.rgb/a.a : float3(0));
      b.rgb = blendToCoordinates(b.a > 0.0 ? b.rgb/b.a : float3(0));
      if (blendSpace == 0 || blendSpace == 3) {
        float neutral = blendSpace == 0 ? 1e-6 : 1e-4;
        bool powerlessA = a.y < neutral || a.a == 0.0;
        bool powerlessB = b.y < neutral || b.a == 0.0;
        if (powerlessA) a.z = b.z;
        if (powerlessB) b.z = a.z;
        float delta = mod(b.z-a.z+540.0,360.0)-180.0;
        if (delta == -180.0) delta = 180.0;
        if (powerlessA || powerlessB) delta = 0.0;
        else if (blendLongestHue) delta += delta > 0.0 ? -360.0 : 360.0;
        b.z = a.z+delta;
      }
      return blendPrepared(a,b,t);
    }
  )";
}
}  // namespace vecto::renderer::detail
