#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace vecto::renderer::gltf {
// Optional diagnostic histogram: fixed storage, all samples retained as counts.
// Quantiles are conservative 0.01 ms upper bounds; overflow uses the maximum.
struct RenderTiming final {
  std::array<std::uint64_t,10001> bins{};
  std::uint64_t count{};
  double maximum{};
  void add(double value) {
    if(!std::isfinite(value) || value<0)return;
    ++bins[std::min<std::size_t>(10000,std::size_t(value*100))];++count;maximum=std::max(maximum,value);
  }
  double p95() const {
    if(!count)return 0;
    std::uint64_t total{};const auto target=(count*95+99)/100;
    for(std::size_t i=0;i<bins.size();++i)if((total+=bins[i])>=target)return i==10000?maximum:double(i+1)/100;
    return 0;
  }
};
}
