#pragma once
#include "inflate_membrane.hpp"

namespace vecto::core::inflate_detail {
// Factor mass*I + tension*cyclic-Laplacian once for the immutable reference skin.
// Pressure iterations and animated fields only change the right-hand side.
struct ElasticResponse {
  std::vector<double> reciprocal,upper,correction;
  double off{},gamma{},scale{};
  ElasticResponse(std::size_t n,double mass,double tension)
      : reciprocal(n),upper(n),correction(n),off(-tension),gamma(-(mass+2*tension)) {
    const double diagonal=mass+2*tension;
    for (std::size_t i=0;i<n;++i) {
      const double d=diagonal-(i==0 ? gamma : i+1==n ? off*off/gamma : 0);
      reciprocal[i]=1/(d-(i ? off*upper[i-1] : 0));
      upper[i]=off*reciprocal[i];
      const double u=i==0 ? gamma : i+1==n ? off : 0;
      correction[i]=(u-(i ? off*correction[i-1] : 0))*reciprocal[i];
    }
    for (std::size_t i=n-1;i-- > 0;) correction[i]-=upper[i]*correction[i+1];
    scale=1/(1+correction[0]+off*correction[n-1]/gamma);
  }
  [[nodiscard]] std::vector<Point> apply(const std::vector<Point>& rhs) const {
    const auto n=rhs.size();
    std::vector<Point> result(n);
    for (std::size_t i=0;i<n;++i)
      result[i]=mul(sub(rhs[i],i ? mul(result[i-1],off) : Point{}),reciprocal[i]);
    for (std::size_t i=n-1;i-- > 0;) result[i]=sub(result[i],mul(result[i+1],upper[i]));
    const auto factor=mul(add(result[0],mul(result[n-1],off/gamma)),scale);
    for (std::size_t i=0;i<n;++i) result[i]=sub(result[i],mul(factor,correction[i]));
    return result;
  }
};
} // namespace vecto::core::inflate_detail
