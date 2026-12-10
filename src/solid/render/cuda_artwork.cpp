#include "vecto/platform/environment.hpp"
#include "cuda_artwork.hpp"
#include "artwork_conversion.hpp"
#include "scene.hpp"
#include "vecto/color/rgb_space.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include "external_handle.hpp"

namespace vecto::solid {
ExternalArtwork::~ExternalArtwork() {
  close_external_handle(memory_fd);
  close_external_handle(ready_fd);
}
std::size_t artwork_level_pixels(unsigned width, unsigned height) noexcept {
  std::size_t total=std::size_t(width)*height;
  while (width>1 || height>1) {
    width=(width+1)/2;height=(height+1)/2;
    total+=std::size_t(width)*height;
  }
  return total;
}
namespace {
// Every import is released on scope exit, after the stream has finished with it.
struct Imports {
  CUstream stream{};
  CUexternalMemory memory{};
  CUmipmappedArray mapped{};
  CUexternalSemaphore ready{};
  CUtexObject texture{};
  // Users first (the stream), then the texture, the mapping and the memory it maps:
  // a mapped array is not freed with its external memory.
  ~Imports() {
    if (stream) cuda().cuStreamSynchronize(stream);
    if (texture) cuda().cuTexObjectDestroy(texture);
    if (mapped) cuda().cuMipmappedArrayDestroy(mapped);
    if (ready) cuda().cuDestroyExternalSemaphore(ready);
    if (memory) cuda().cuDestroyExternalMemory(memory);
  }
};
int duplicate(int handle) {
  return duplicate_external_handle(handle,"Artwork handle unavailable");
}
}
void convert_external_artwork(const CudaWavefront& kernels, const ExternalArtwork& source,
    core::RenderingSpace space, CUstream stream, Buffer& levels,unsigned mode) {
  const auto started=std::chrono::steady_clock::now();
  const std::lock_guard lock(source.import_mutex);
  const unsigned width=source.width,height=source.height;
  if (!width || !height || !source.bytes) throw std::runtime_error("Invalid presenter artwork");
  levels.allocate(artwork_level_pixels(width,height)*sizeof(Pixel));
  Imports imports;
  CUDA_EXTERNAL_MEMORY_HANDLE_DESC memory{};
  int memory_handle=duplicate(source.memory_fd);
  describe_external_memory(memory,memory_handle);memory.size=source.bytes;
  memory.flags=source.dedicated ? CUDA_EXTERNAL_MEMORY_DEDICATED : 0u;
  // A failed import leaves the duplicate with the caller.
  if (const auto result=cuda().cuImportExternalMemory(&imports.memory,&memory);result!=CUDA_SUCCESS) {
    close_external_handle(memory_handle);cuda_check(result);
  }
  release_imported_handle(memory_handle);
  imports.stream=stream;
  CUDA_EXTERNAL_MEMORY_MIPMAPPED_ARRAY_DESC mapping{};
  mapping.arrayDesc.Width=width;mapping.arrayDesc.Height=height;
  mapping.arrayDesc.Format=CU_AD_FORMAT_HALF;mapping.arrayDesc.NumChannels=4;
  mapping.arrayDesc.Flags=CUDA_ARRAY3D_COLOR_ATTACHMENT; // Skia rendered into it.
  mapping.numLevels=1;
  cuda_check(cuda().cuExternalMemoryGetMappedMipmappedArray(&imports.mapped,imports.memory,&mapping));
  CUarray image{};
  cuda_check(cuda().cuMipmappedArrayGetLevel(&image,imports.mapped,0));
  // The presenter signalled once; only the first importer may wait for it.
  if (source.ready_fd >= 0 && !source.waited.load()) {
    CUDA_EXTERNAL_SEMAPHORE_HANDLE_DESC semaphore{};
    int ready_handle = duplicate(source.ready_fd);
    describe_external_semaphore(semaphore, ready_handle);
    if (const auto result = cuda().cuImportExternalSemaphore(&imports.ready, &semaphore);
        result != CUDA_SUCCESS) {
      close_external_handle(ready_handle);
      cuda_check(result);
    }
    release_imported_handle(ready_handle);
    CUDA_EXTERNAL_SEMAPHORE_WAIT_PARAMS wait{};
    cuda_check(cuda().cuWaitExternalSemaphoresAsync(&imports.ready, &wait, 1, stream));
    source.waited.store(true);
  }
  CUDA_RESOURCE_DESC resource{};
  resource.resType=CU_RESOURCE_TYPE_ARRAY;resource.res.array.hArray=image;
  CUDA_TEXTURE_DESC sampling{};
  for (auto& address:sampling.addressMode) address=CU_TR_ADDRESS_MODE_CLAMP;
  sampling.filterMode=CU_TR_FILTER_MODE_POINT;
  cuda_check(cuda().cuTexObjectCreate(&imports.texture,&resource,&sampling,nullptr));
  ArtworkConversion conversion;
  conversion.source=imports.texture;conversion.target=reinterpret_cast<Pixel*>(levels.data);
  conversion.width=width;conversion.height=height;
  conversion.signed_prefix=source.signed_prefix;conversion.mode=mode;
  conversion.raw_data=source.raw_data;
  const auto matrix=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(space));
  std::copy(std::begin(matrix.m),std::end(matrix.m),conversion.to_rendering);
  kernels.artwork(conversion,stream);
  auto* level=reinterpret_cast<Pixel*>(levels.data);
  for (unsigned w=width,h=height;w>1 || h>1;w=(w+1)/2,h=(h+1)/2) {
    ArtworkLevel next{level,level+std::size_t(w)*h,w,h};
    kernels.artwork_level(next,stream);
    level+=std::size_t(w)*h;
  }
  if(mode && vecto::platform::environment_set("VECTO_ARTWORK_CONVERSION_TRACE")) {
    cuda_check(cuda().cuStreamSynchronize(stream));unsigned mips=1;
    for(unsigned w=width,h=height;w>1 || h>1;w=(w+1)/2,h=(h+1)/2)++mips;
    std::fprintf(stderr,"Artwork conversion renderer=path_tracer width=%u height=%u mode=%u mips=%u bytes=%zu completion_ms=%.3f\n",
        width,height,mode,mips,artwork_level_pixels(width,height)*sizeof(Pixel),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count());
  }
}
}
