#pragma once
#include <cuda.h>
#include "dynamic_library.hpp"
#include <stdexcept>
#include <string>

namespace vecto::solid {
// Only the NVIDIA adapter touches this table. In particular, forced CPU does not
// acquire libcuda or libnvoptix. SDK macros retain each function's actual ABI name.
#define VECTO_CUDA_FUNCTIONS(X) \
  X(cuGetErrorString) X(cuMemFree) X(cuMemAlloc) X(cuMemcpyHtoD) \
  X(cuMemcpyHtoDAsync) X(cuMemcpyDtoH) X(cuMemcpyDtoHAsync) X(cuMemcpyDtoDAsync) \
  X(cuMemcpy2D) X(cuMemcpy2DAsync) X(cuMemsetD32Async) \
  X(cuMemHostAlloc) X(cuMemFreeHost) X(cuArray3DCreate) X(cuArrayDestroy) X(cuMemcpy3D) \
  X(cuTexObjectCreate) X(cuTexObjectDestroy) \
  X(cuStreamSynchronize) X(cuCtxSetCurrent) X(cuCtxDestroy) X(cuCtxCreate) X(cuCtxGetStreamPriorityRange) \
  X(cuInit) X(cuDeviceGet) X(cuDeviceGetCount) X(cuDeviceGetName) X(cuDeviceGetUuid) \
  X(cuStreamCreate) X(cuStreamCreateWithPriority) X(cuStreamDestroy) \
  X(cuEventCreate) X(cuEventDestroy) X(cuEventRecord) X(cuStreamWaitEvent) X(cuEventSynchronize) X(cuEventElapsedTime) \
  X(cuImportExternalMemory) X(cuExternalMemoryGetMappedMipmappedArray) X(cuMipmappedArrayGetLevel) \
  X(cuMipmappedArrayDestroy) X(cuDestroyExternalMemory) \
  X(cuImportExternalSemaphore) X(cuSignalExternalSemaphoresAsync) X(cuWaitExternalSemaphoresAsync) \
  X(cuDestroyExternalSemaphore) \
  X(cuModuleLoad) X(cuModuleUnload) X(cuModuleGetFunction) X(cuModuleGetGlobal) X(cuLaunchKernel)
struct CudaDriver {
  void* library{};
#define VECTO_DECLARE_CUDA(name) decltype(&::name) name{};
  VECTO_CUDA_FUNCTIONS(VECTO_DECLARE_CUDA)
#undef VECTO_DECLARE_CUDA
  CudaDriver() {
    std::string error;
    library=open_cuda_driver_library(error);
    if (!library) throw std::runtime_error("NVIDIA driver unavailable: "+error);
    try {
#define VECTO_STRINGIFY_INNER(name) #name
#define VECTO_STRINGIFY(name) VECTO_STRINGIFY_INNER(name)
#define VECTO_LOAD_CUDA(name) \
      name=reinterpret_cast<decltype(name)>(dynamic_library_symbol(library,VECTO_STRINGIFY(name))); \
      if (!name) throw std::runtime_error("NVIDIA driver missing " VECTO_STRINGIFY(name));
      VECTO_CUDA_FUNCTIONS(VECTO_LOAD_CUDA)
#undef VECTO_LOAD_CUDA
#undef VECTO_STRINGIFY
#undef VECTO_STRINGIFY_INNER
    } catch (...) { close_dynamic_library(library); library=nullptr; throw; }
  }
  ~CudaDriver() { close_dynamic_library(library); }
};
#undef VECTO_CUDA_FUNCTIONS
inline CudaDriver& cuda() { static CudaDriver driver; return driver; }
}
