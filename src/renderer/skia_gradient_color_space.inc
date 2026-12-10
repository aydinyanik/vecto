// Shared inverse interpolation-space conversions for ramps and point fields.
constexpr std::string_view gradient_color_space_source() noexcept {
  return R"(
    float3 rampOklabRgb(float3 lab) {
      float3 lms=float3(lab.x + .3963377774*lab.y + .2158037573*lab.z,
                       lab.x - .1055613458*lab.y - .0638541728*lab.z,
                       lab.x - .0894841775*lab.y - 1.2914855480*lab.z);
      lms=lms*lms*lms;
      return float3(dot(float3(4.0767416621,-3.3077115913,.2309699292),lms),
                    dot(float3(-1.2684380046,2.6097574011,-.3413193965),lms),
                    dot(float3(-.0041960863,-.7034186147,1.7076147010),lms));
    }
    float labInverse(float v) { return v>6.0/29.0 ? v*v*v : (116.0*v-16.0)*27.0/24389.0; }
    float3 rampLabRgb(float3 lab) {
      float fy=(lab.x+16.0)/116.0;
      float x=.964295676429568*labInverse(fy+lab.y/500.0), y=labInverse(fy),
            z=.825104602510460*labInverse(fy-lab.z/200.0);
      return float3(3.13413595699587*x-1.61738633216125*y-.490661946008353*z,
                    -.97879550291209*x+1.91625456725952*y+.0334427311613195*z,
                    .0719553798841168*x-.228976826415833*y+1.40538605832413*z);
    }
    float srgbDecode(float v) {
      float a=abs(v);
      return sign(v)*(a<=0.04045 ? a/12.92 : pow((a+0.055)/1.055,2.4));
    }
    float3 rampLinearRgb(float3 polar) {
      float angle=polar.z*0.017453292519943295;
      return rampOklabRgb(float3(polar.x,polar.y*cos(angle),polar.y*sin(angle)));
    }
    float3 gradientCoordinatesRgb(float3 value, float space) {
      if (space<0.5) return rampLinearRgb(value);
      if (space<1.5) return rampOklabRgb(value);
      if (space<2.5) return rampLabRgb(value);
      if (space<3.5) {
        float angle=value.z*0.017453292519943295;
        return rampLabRgb(float3(value.x,value.y*cos(angle),value.y*sin(angle)));
      }
      if (space<4.5) return float3(srgbDecode(value.x),srgbDecode(value.y),srgbDecode(value.z));
      return value;
    }
  )";
}
