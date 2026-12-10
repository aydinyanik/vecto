#include "cuda_openpbr_luts.hpp"
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>

// Include only the original table data, not a second host BSDF implementation.
#define OPENPBR_ENERGY_TABLES_USE_UINT16 1
#define OPENPBR_UINT16 std::uint16_t
#define OPENPBR_CONSTEXPR_GLOBAL static constexpr
#define OPENPBR_MAYBE_CONSTEXPR_GLOBAL static const
using glm::vec3;
#include <impl/data/openpbr_energy_arrays.h>
#include <impl/data/openpbr_ltc_array.h>
#undef OPENPBR_ENERGY_TABLES_USE_UINT16
#undef OPENPBR_UINT16
#undef OPENPBR_CONSTEXPR_GLOBAL
#undef OPENPBR_MAYBE_CONSTEXPR_GLOBAL

namespace vecto::solid {
CudaOpenPbrLuts::CudaOpenPbrLuts(CUmodule module) {
  try {
    const auto energy=[&](unsigned id,const auto& table,unsigned height,unsigned depth) {
      std::vector<float> values(std::size(table));
      std::transform(std::begin(table),std::end(table),values.begin(),
          [](auto value) {return float(value)*(1.f/65535.f);});
      upload(id,values.data(),OpenPBR_EnergyTableSize,height,depth,1);
    };
    constexpr unsigned size=OpenPBR_EnergyTableSize;
    energy(OpenPBR_LutId_IdealDielectricEnergyComplement,OpenPBR_IdealDielectricEnergyComplement_Array,size,size);
    energy(OpenPBR_LutId_IdealDielectricAverageEnergyComplement,OpenPBR_IdealDielectricAverageEnergyComplement_Array,size,1);
    energy(OpenPBR_LutId_IdealDielectricReflectionRatio,OpenPBR_IdealDielectricReflectionRatio_Array,size,1);
    energy(OpenPBR_LutId_OpaqueDielectricEnergyComplement,OpenPBR_OpaqueDielectricEnergyComplement_Array,size,size);
    energy(OpenPBR_LutId_OpaqueDielectricAverageEnergyComplement,OpenPBR_OpaqueDielectricAverageEnergyComplement_Array,size,1);
    energy(OpenPBR_LutId_IdealMetalEnergyComplement,OpenPBR_IdealMetalEnergyComplement_Array,size,1);
    energy(OpenPBR_LutId_IdealMetalAverageEnergyComplement,OpenPBR_IdealMetalAverageEnergyComplement_Array,1,1);
    std::vector<float> ltc(std::size(OpenPBR_LTC_Array)*4);
    for (std::size_t n=0;n<std::size(OpenPBR_LTC_Array);++n) {
      ltc[n*4]=OpenPBR_LTC_Array[n].x;ltc[n*4+1]=OpenPBR_LTC_Array[n].y;ltc[n*4+2]=OpenPBR_LTC_Array[n].z;
    }
    upload(OpenPBR_LutId_LTC,ltc.data(),OpenPBR_LTCTableSize,OpenPBR_LTCTableSize,1,4);
    CUdeviceptr address{};std::size_t bytes{};
    cuda_check(cuda().cuModuleGetGlobal(&address,&bytes,module,"solid_openpbr_luts"));
    if (bytes!=sizeof(textures_)) throw std::runtime_error("Invalid CUDA OpenPBR lookup-table ABI");
    cuda_check(cuda().cuMemcpyHtoD(address,textures_.data(),bytes));
  } catch (...) {release();throw;}
}
CudaOpenPbrLuts::~CudaOpenPbrLuts() {release();}
void CudaOpenPbrLuts::release() {
  for (auto& texture:textures_) if (texture) {cuda().cuTexObjectDestroy(texture);texture=0;}
  for (auto& array:arrays_) if (array) {cuda().cuArrayDestroy(array);array=nullptr;}
}
void CudaOpenPbrLuts::upload(unsigned id,const float* data,unsigned width,unsigned height,unsigned depth,unsigned channels) {
  CUDA_ARRAY3D_DESCRIPTOR array{};
  array.Width=width;array.Height=height;array.Depth=depth>1 ? depth : 0;
  array.Format=CU_AD_FORMAT_FLOAT;array.NumChannels=channels;
  cuda_check(cuda().cuArray3DCreate(&arrays_[id],&array));++buffer_allocations;
  CUDA_MEMCPY3D copy{};
  copy.srcMemoryType=CU_MEMORYTYPE_HOST;copy.srcHost=data;
  copy.srcPitch=std::size_t(width)*channels*sizeof(float);copy.srcHeight=height;
  copy.dstMemoryType=CU_MEMORYTYPE_ARRAY;copy.dstArray=arrays_[id];
  copy.WidthInBytes=copy.srcPitch;copy.Height=height;copy.Depth=depth;
  cuda_check(cuda().cuMemcpy3D(&copy));
  CUDA_RESOURCE_DESC resource{};
  resource.resType=CU_RESOURCE_TYPE_ARRAY;resource.res.array.hArray=arrays_[id];
  CUDA_TEXTURE_DESC texture{};
  for (auto& mode:texture.addressMode) mode=CU_TR_ADDRESS_MODE_CLAMP;
  texture.filterMode=CU_TR_FILTER_MODE_LINEAR;texture.flags=CU_TRSF_NORMALIZED_COORDINATES;
  texture.maxAnisotropy=1;
  cuda_check(cuda().cuTexObjectCreate(&textures_[id],&resource,&texture,nullptr));
  bytes_+=copy.WidthInBytes*height*depth;
}
}
