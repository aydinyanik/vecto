#pragma once
#include "vecto/core/rendering_space.hpp"
#include <array>

namespace vecto::color {
// Linear Rec.709 is a source/export/view basis, not a 3D document option.
enum class LinearRgbSpace { rec709, acescg, rec2020 };
// Trivial data also copied verbatim into CUDA constant launch parameters.
struct RgbMatrix { float m[9]; };
inline constexpr RgbMatrix kIdentityRgbMatrix{{1,0,0, 0,1,0, 0,0,1}};
[[nodiscard]] constexpr LinearRgbSpace rendering_rgb_space(core::RenderingSpace space) noexcept {
  return space == core::RenderingSpace::acescg ? LinearRgbSpace::acescg : LinearRgbSpace::rec2020;
}
namespace detail {
// Row-major matrices derived from normalized primary XYZ matrices: Rec.709 and
// BT.2020 use D65 (x=.3127,y=.3290); ACEScg uses AP1/D60 (x=.32168,y=.33767).
// AP1: (.713,.293),(.165,.830),(.128,.044). Bradford adaptation D60 -> D65
// precedes XYZ -> Rec.709. No transfer function, exposure, clipping or gamut map.
[[nodiscard]] constexpr RgbMatrix to_rec709(LinearRgbSpace space) noexcept {
  switch (space) {
    case LinearRgbSpace::rec709: return kIdentityRgbMatrix;
    case LinearRgbSpace::acescg: return {{
      1.705050993f,-.621792121f,-.083258872f,
      -.130256418f,1.140804737f,-.010548319f,
      -.024003357f,-.128968976f,1.152972333f}};
    case LinearRgbSpace::rec2020: return {{
      1.660491002f,-.587641139f,-.072849863f,
      -.124550475f,1.132899897f,-.008349422f,
      -.018150763f,-.100578898f,1.118729661f}};
  }
  return kIdentityRgbMatrix;
}
[[nodiscard]] constexpr RgbMatrix inverse(RgbMatrix a) noexcept {
  const auto* m=a.m;
  const double c0=double(m[4])*m[8]-double(m[5])*m[7];
  const double c1=double(m[5])*m[6]-double(m[3])*m[8];
  const double c2=double(m[3])*m[7]-double(m[4])*m[6];
  const double d=m[0]*c0+m[1]*c1+m[2]*c2;
  return {{float(c0/d),float((double(m[2])*m[7]-double(m[1])*m[8])/d),float((double(m[1])*m[5]-double(m[2])*m[4])/d),
    float(c1/d),float((double(m[0])*m[8]-double(m[2])*m[6])/d),float((double(m[2])*m[3]-double(m[0])*m[5])/d),
    float(c2/d),float((double(m[1])*m[6]-double(m[0])*m[7])/d),float((double(m[0])*m[4]-double(m[1])*m[3])/d)}};
}
[[nodiscard]] constexpr RgbMatrix multiply(RgbMatrix a,RgbMatrix b) noexcept {
  RgbMatrix result;
  for (unsigned r=0;r<3;++r) for (unsigned c=0;c<3;++c) {
    double sum=0;
    for (unsigned k=0;k<3;++k) sum+=double(a.m[r*3+k])*b.m[k*3+c];
    result.m[r*3+c]=float(sum);
  }
  return result;
}
} // namespace detail
[[nodiscard]] constexpr RgbMatrix rgb_transform(LinearRgbSpace from,LinearRgbSpace to) noexcept {
  if (from==to) return kIdentityRgbMatrix;
  return detail::multiply(detail::inverse(detail::to_rec709(to)),detail::to_rec709(from));
}
[[nodiscard]] constexpr std::array<double,3> transform_rgb(RgbMatrix matrix,std::array<double,3> rgb) noexcept {
  const auto* m=matrix.m;
  return {m[0]*rgb[0]+m[1]*rgb[1]+m[2]*rgb[2],
          m[3]*rgb[0]+m[4]*rgb[1]+m[5]*rgb[2],
          m[6]*rgb[0]+m[7]*rgb[1]+m[8]*rgb[2]};
}
} // namespace vecto::color
