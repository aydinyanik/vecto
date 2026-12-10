#pragma once
#include "runtime_files.hpp"
#include <embree4/rtcore.h>
#include "dynamic_library.hpp"
#include <filesystem>
#include <stdexcept>
#include <string>

namespace vecto::solid {
// Like CUDA/OptiX and OIDN, load the optional adapter only on first use. Keep
// the process-wide ABI table alive across hot switches; renderer resources are
// still owned and released by CpuRenderer. No Embree/TBB load on NVIDIA startup.
#define VECTO_EMBREE_FUNCTIONS(X) \
  X(rtcNewDevice) X(rtcReleaseDevice) X(rtcSetDeviceMemoryMonitorFunction) X(rtcGetDeviceError) X(rtcGetDeviceProperty) \
  X(rtcNewScene) X(rtcReleaseScene) X(rtcCommitScene) X(rtcSetSceneFlags) X(rtcIntersect1) X(rtcOccluded1) \
  X(rtcNewGeometry) X(rtcSetNewGeometryBuffer) X(rtcSetSharedGeometryBuffer) X(rtcCommitGeometry) X(rtcReleaseGeometry) \
  X(rtcAttachGeometry) X(rtcAttachGeometryByID) X(rtcSetGeometryInstancedScene) X(rtcSetGeometryTransform) X(rtcSetGeometryMask) \
  X(rtcUpdateGeometryBuffer) X(rtcSetGeometryBuildQuality)
struct EmbreeRuntime {
  void* library{};
#define VECTO_EMBREE_DECLARE(name) decltype(&::name) name{};
  VECTO_EMBREE_FUNCTIONS(VECTO_EMBREE_DECLARE)
#undef VECTO_EMBREE_DECLARE
  EmbreeRuntime() {
#if defined(_WIN32)
    const auto path=solid_runtime_path("embree-cpu/embree4.dll");
#else
    const auto path=solid_runtime_path("embree-cpu/lib/libembree4.so.4");
#endif
    // oneTBB has process-lifetime worker/TLS teardown. A short CPU run can still
    // have workers retiring when our static table's destructor calls dlclose;
    // retain their code until the loader's process-finalization boundary.
    std::string error;
    library=open_dynamic_library(path,true,error);
    if (!library) throw std::runtime_error("Embree CPU runtime: "+error);
    try {
#define VECTO_EMBREE_LOAD(name) \
      name=reinterpret_cast<decltype(name)>(dynamic_library_symbol(library,#name)); \
      if (!name) throw std::runtime_error("Embree CPU runtime missing " #name);
      VECTO_EMBREE_FUNCTIONS(VECTO_EMBREE_LOAD)
#undef VECTO_EMBREE_LOAD
    } catch (...) {close_dynamic_library(library);library=nullptr;throw;}
  }
  ~EmbreeRuntime() {close_dynamic_library(library);}
};
#undef VECTO_EMBREE_FUNCTIONS
inline EmbreeRuntime& embree_runtime() {static EmbreeRuntime runtime;return runtime;}
}
