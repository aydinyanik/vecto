#include "cpu_denoiser.hpp"
#include "runtime_files.hpp"
#include "dynamic_library.hpp"
#include "catcher_composite.hpp"
#include <OpenImageDenoise/oidn.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace vecto::solid {
namespace {
// Loading this CPU-only directory cannot discover a vendor GPU denoising plugin.
// The NVIDIA path does not instantiate this adapter or load any OIDN runtime.
#define VECTO_OIDN_FUNCTIONS(X) \
  X(oidnNewDevice) X(oidnSetDeviceInt) X(oidnSetDeviceBool) X(oidnGetDeviceInt) X(oidnCommitDevice) \
  X(oidnReleaseDevice) X(oidnGetDeviceError) X(oidnNewFilter) X(oidnReleaseFilter) \
  X(oidnSetSharedFilterImage) X(oidnSetFilterBool) X(oidnSetFilterInt) \
  X(oidnSetFilterProgressMonitorFunction) X(oidnCommitFilter) X(oidnExecuteFilter)
struct Runtime {
  void* library{};
#define VECTO_OIDN_DECLARE(name) decltype(&::name) name{};
  VECTO_OIDN_FUNCTIONS(VECTO_OIDN_DECLARE)
#undef VECTO_OIDN_DECLARE
  Runtime() {
    const auto path=solid_runtime_path(VECTO_SOLID_OIDN);
    std::string error;
    library=open_dynamic_library(path,false,error);
    if (!library) throw std::runtime_error("OIDN CPU runtime: "+error);
    try {
#define VECTO_OIDN_LOAD(name) \
      name=reinterpret_cast<decltype(name)>(dynamic_library_symbol(library,#name)); \
      if (!name) throw std::runtime_error("OIDN CPU runtime missing " #name);
      VECTO_OIDN_FUNCTIONS(VECTO_OIDN_LOAD)
#undef VECTO_OIDN_LOAD
    } catch (...) {close_dynamic_library(library);library=nullptr;throw;}
  }
  ~Runtime() {close_dynamic_library(library);}
};
#undef VECTO_OIDN_FUNCTIONS
}
struct CpuDenoiser::Impl {
  Runtime api;
  std::shared_ptr<RenderBudget::Reservation> reservation;
  OIDNDevice device{};
  OIDNFilter filter{};
  RenderResult filtered;
  std::vector<Vec3> input,output;
  const DenoiseProgress* progress{};
  unsigned pass{},passes{1};
  unsigned width{},height{};
  unsigned threads{};
  ~Impl() {
    if (filter) api.oidnReleaseFilter(filter);
    if (device) api.oidnReleaseDevice(device);
  }
  OIDNError error() {
    const char* message{};
    const auto error=api.oidnGetDeviceError(device,&message);
    if (error!=OIDN_ERROR_NONE && error!=OIDN_ERROR_CANCELLED)
      throw std::runtime_error(std::string("OIDN CPU: ")+(message ? message : "unknown error"));
    return error;
  }
  bool proceed(double fraction) const {return !progress || !*progress || (*progress)(fraction);}
  void resize(unsigned w,unsigned h,bool catcher,bool primary) {
    const auto count=std::size_t(w)*h;
    // OIDN exposes a soft scratch target, not allocation callbacks. Reserve that
    // target plus all host passes; vendor RSS remains a separately measured metric.
    const std::size_t bytes=(256ULL<<20)+count*(sizeof(Pixel)+(primary ? sizeof(Pixel) : 0)+
        (catcher ? sizeof(ReceiverLighting) : 0)+sizeof(DenoiserGuide)+2*sizeof(Vec3)+sizeof(unsigned));
    if (width==w && height==h && filtered.receiver.size()==(catcher ? count : 0) &&
        filtered.artwork.capacity()==(primary ? count : 0)) return;
    reservation->resize(std::max(bytes,reservation->bytes));
    filtered={};std::vector<Vec3>().swap(input);std::vector<Vec3>().swap(output);
    reservation->resize(bytes);
    filtered.color.resize(count);filtered.receiver.resize(catcher ? count : 0);filtered.guides.resize(count);
    filtered.artwork.reserve(primary ? count : 0);
    width=w;height=h;input.resize(count);output.resize(count);
    api.oidnSetSharedFilterImage(filter,"color",input.data(),OIDN_FORMAT_FLOAT3,w,h,0,sizeof(Vec3),0);
    api.oidnSetSharedFilterImage(filter,"output",output.data(),OIDN_FORMAT_FLOAT3,w,h,0,sizeof(Vec3),0);
    api.oidnSetSharedFilterImage(filter,"albedo",filtered.guides.data(),OIDN_FORMAT_FLOAT3,w,h,offsetof(DenoiserGuide,albedo),sizeof(DenoiserGuide),0);
    api.oidnSetSharedFilterImage(filter,"normal",filtered.guides.data(),OIDN_FORMAT_FLOAT3,w,h,offsetof(DenoiserGuide,normal),sizeof(DenoiserGuide),0);
    api.oidnCommitFilter(filter);error();
  }
};
CpuDenoiser::CpuDenoiser(unsigned threads,std::shared_ptr<RenderBudget> budget) : impl_(std::make_unique<Impl>()) {
  auto& i=*impl_;
  if (!budget) budget=std::make_shared<RenderBudget>();
  i.reservation=budget->reserve(RenderAllocation::films,256ULL<<20);
  i.device=i.api.oidnNewDevice(OIDN_DEVICE_TYPE_CPU);i.error();
  if (!i.device) throw std::runtime_error("Cannot create OIDN CPU device");
  i.api.oidnSetDeviceInt(i.device,"numThreads",int(threads));
  // Do not change affinity of the render worker shared with Embree/transport.
  i.api.oidnSetDeviceBool(i.device,"setAffinity",false);
  i.api.oidnCommitDevice(i.device);i.error();
  i.threads=unsigned(i.api.oidnGetDeviceInt(i.device,"numThreads"));
  if (!i.threads || i.threads>threads) throw std::runtime_error("OIDN_NUM_THREADS exceeds the shared CPU rendering budget");
  if (i.api.oidnGetDeviceInt(i.device,"version")!=20501)
    throw std::runtime_error("The qualified CPU denoiser requires OIDN 2.5.1");
  i.filter=i.api.oidnNewFilter(i.device,"RT");i.error();
  i.api.oidnSetFilterBool(i.filter,"hdr",true);
  i.api.oidnSetFilterBool(i.filter,"srgb",false);
  i.api.oidnSetFilterBool(i.filter,"cleanAux",false); // stochastic coverage and first-hit guides are noisy
  i.api.oidnSetFilterInt(i.filter,"quality",OIDN_QUALITY_BALANCED);
  i.api.oidnSetFilterInt(i.filter,"maxMemoryMB",256); // soft OIDN scratch target, not an RSS accounting claim
  i.api.oidnSetFilterProgressMonitorFunction(i.filter,[](void* context,double n) {
    const auto& state=*static_cast<Impl*>(context);
    return state.proceed((double(state.pass)+n)/state.passes);
  },&i);
  i.error();
}
CpuDenoiser::~CpuDenoiser() = default;
bool CpuDenoiser::filter(const RenderResult& sums,unsigned samples,unsigned width,unsigned height,const DenoiseProgress& progress) {
  auto& i=*impl_;
  const auto count=std::size_t(width)*height;
  const bool catcher=!sums.receiver.empty();
  const bool primary=!sums.artwork.empty();
  if (primary && sums.artwork.size()!=count) throw std::runtime_error("Invalid resolved artwork film");
  if (!samples || !count || sums.color.size()!=count || sums.guides.size()!=count || (catcher && sums.receiver.size()!=count))
    throw std::runtime_error("Invalid CPU denoiser film");
  if (!sums.sample_counts.empty() && (sums.sample_counts.size()!=count ||
      std::find(sums.sample_counts.begin(),sums.sample_counts.end(),0u)!=sums.sample_counts.end()))
    throw std::runtime_error("Invalid CPU denoiser sample counts");
  const auto samples_at=[&](std::size_t n) {return sums.sample_counts.empty() ? samples : sums.sample_counts[n];};
  i.progress=&progress;i.pass=0;i.passes=primary ? 2 : catcher ? 3 : 1;
  if (!i.proceed(0)) return false;
  i.resize(width,height,catcher,primary);
  i.filtered.rendering_space=sums.rendering_space;
  i.filtered.sample_counts=sums.sample_counts;
  if (i.filtered.sample_counts.empty()) i.filtered.sample_counts.assign(count,samples);
  for (std::size_t n=0;n<count;++n) {
    if (n%4096==0 && !i.proceed(0)) return false;
    const auto& guide=sums.guides[n];auto& target=i.filtered.guides[n];
    const auto scale=1.f/float(samples_at(n));
    target.albedo={std::clamp(guide.albedo.x*scale,0.f,1.f),std::clamp(guide.albedo.y*scale,0.f,1.f),std::clamp(guide.albedo.z*scale,0.f,1.f)};
    const auto length=std::sqrt(guide.normal.x*guide.normal.x+guide.normal.y*guide.normal.y+guide.normal.z*guide.normal.z);
    target.normal=length>1e-6f ? Vec3{guide.normal.x/length,guide.normal.y/length,guide.normal.z/length} : Vec3{};
  }
  i.filtered.artwork.clear();
  if (primary) {
    i.filtered.artwork.resize(count);
    for (std::size_t n=0;n<count;++n) {
      i.filtered.artwork[n]=average_pixel(sums.artwork[n],samples_at(n));
      i.filtered.color[n]=i.filtered.artwork[n];
      i.filtered.color[n].a=sums.color[n].a/float(samples_at(n));
    }
    // OIDN accepts nonnegative HDR. Filter the two signed residual components,
    // preserving exact artwork, alpha and zero-alpha shadow corrections.
    for (unsigned pass=0;pass<2;++pass) {
      const float sign=pass ? -1.f : 1.f;
      for (std::size_t n=0;n<count;++n) {
        const auto color=average_pixel(sums.color[n],samples_at(n));const auto art=i.filtered.artwork[n];
        i.input[n]={std::max(0.f,sign*(color.r-art.r)),std::max(0.f,sign*(color.g-art.g)),std::max(0.f,sign*(color.b-art.b))};
      }
      if (!i.proceed(0)) return false;
      i.api.oidnExecuteFilter(i.filter);
      if (i.error()==OIDN_ERROR_CANCELLED || !i.proceed(1)) return false;
      for (std::size_t n=0;n<count;++n) {
        i.filtered.color[n].r+=sign*i.output[n].x;
        i.filtered.color[n].g+=sign*i.output[n].y;
        i.filtered.color[n].b+=sign*i.output[n].z;
      }
      ++i.pass;
    }
    return i.proceed(1);
  }
  // As on OptiX, denoise the colour of the covered samples (unpremultiplied by
  // coverage), then reassociate with the unfiltered coverage. Masks are never filtered.
  // Catcher films filter both receiver estimates per unit of receiver weight first.
  for (unsigned pass=1;pass<=3;++pass) {
    const unsigned layer=pass%3; // 1 baseline, 2 with objects, 0 foreground
    if (layer && !catcher) continue;
    for (std::size_t n=0;n<count;++n) {
      const auto& p=sums.color[n];
      const auto value=layer ? (layer==1 ? sums.receiver[n].baseline : sums.receiver[n].with_objects) : Vec3{p.r,p.g,p.b};
      const auto mask=layer ? sums.receiver[n].weight : p.a;
      const auto normalization=mask>0 ? 1.f/mask : 1.f;
      i.input[n]={value.x*normalization,value.y*normalization,value.z*normalization};
    }
    if (!i.proceed(0)) return false;
    i.api.oidnExecuteFilter(i.filter);
    if (i.error()==OIDN_ERROR_CANCELLED || !i.proceed(1)) return false;
    for (std::size_t n=0;n<count;++n) {
      const auto color=i.output[n];
      if (layer) {
        // The canvas terms are averaged, never filtered; the estimates are filtered.
        auto& receiver=i.filtered.receiver[n];
        const auto estimates=std::pair{receiver.baseline,receiver.with_objects};
        receiver=average_receiver(sums.receiver[n],samples_at(n));
        receiver.baseline=estimates.first;receiver.with_objects=estimates.second;
        const auto mask=receiver.weight;
        (layer==1 ? receiver.baseline : receiver.with_objects)={color.x*mask,color.y*mask,color.z*mask};
      } else {
        const auto alpha=sums.color[n].a/float(samples_at(n));
        i.filtered.color[n]={color.x*alpha,color.y*alpha,color.z*alpha,alpha};
      }
    }
    ++i.pass;
  }
  return i.proceed(1);
}
const RenderResult& CpuDenoiser::result() const {return impl_->filtered;}
unsigned CpuDenoiser::threads() const {return impl_->threads;}
std::size_t CpuDenoiser::allocated_bytes() const {
  const auto& i=*impl_;
  return i.input.capacity()*sizeof(Vec3)+i.output.capacity()*sizeof(Vec3)+(i.filtered.color.capacity()+i.filtered.artwork.capacity())*sizeof(Pixel)+
      i.filtered.receiver.capacity()*sizeof(ReceiverLighting)+i.filtered.guides.capacity()*sizeof(DenoiserGuide)+
      i.filtered.sample_counts.capacity()*sizeof(unsigned);
}
}
