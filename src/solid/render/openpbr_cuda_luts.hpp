#pragma once
#include <cuda_runtime.h>
#include <glm/glm.hpp>

extern "C" {
extern __device__ __constant__ cudaTextureObject_t solid_openpbr_luts[8];
}
__device__ __forceinline__ glm::vec4 solid_openpbr_sample_2d(unsigned id,glm::vec2 uv) {
  if (id==7) {
    const auto value=tex2D<float4>(solid_openpbr_luts[id],uv.x,uv.y);
    return {value.x,value.y,value.z,value.w};
  }
  return glm::vec4(tex2D<float>(solid_openpbr_luts[id],uv.x,uv.y));
}
__device__ __forceinline__ glm::vec4 solid_openpbr_sample_3d(unsigned id,glm::vec3 uvw) {
  return glm::vec4(tex3D<float>(solid_openpbr_luts[id],uvw.x,uvw.y,uvw.z));
}
#define OPENPBR_USE_TEXTURE_LUTS 1
#define OPENPBR_SAMPLE_2D_TEXTURE(id,uv) solid_openpbr_sample_2d(id,uv)
#define OPENPBR_SAMPLE_3D_TEXTURE(id,uvw) solid_openpbr_sample_3d(id,uvw)
