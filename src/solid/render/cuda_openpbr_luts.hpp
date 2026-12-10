#pragma once
#include "cuda_buffer.hpp"
#include <array>

namespace vecto::solid {
// Immutable copies of the pinned OpenPBR tables, sampled through its public
// texture hooks. Their lifetime is the native shading module's CUDA context.
class CudaOpenPbrLuts {
 public:
  explicit CudaOpenPbrLuts(CUmodule module);
  ~CudaOpenPbrLuts();
  CudaOpenPbrLuts(const CudaOpenPbrLuts&)=delete;
  CudaOpenPbrLuts& operator=(const CudaOpenPbrLuts&)=delete;
  std::size_t allocated_bytes() const {return bytes_;}
 private:
  void upload(unsigned id,const float* data,unsigned width,unsigned height,unsigned depth,unsigned channels);
  void release();
  std::array<CUarray,8> arrays_{};
  std::array<CUtexObject,8> textures_{};
  std::size_t bytes_{};
};
}
