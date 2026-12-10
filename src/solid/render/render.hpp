#pragma once
#include "scene.hpp"
#include "adaptive_sampling.hpp"
#include "display.hpp"
#include "ray_camera.hpp"
#include "render_identity.hpp"
#include <array>
#include <memory>
#include <string>
#include <span>
#include <functional>
#include <optional>

// CUDA driver handles, declared exactly as cuda.h declares them, so users of the
// renderer need no CUDA headers.
struct CUarray_st; struct CUmipmappedArray_st; struct CUextMemory_st; struct CUextSemaphore_st;
typedef struct CUarray_st* CUarray;
typedef struct CUmipmappedArray_st* CUmipmappedArray;
typedef struct CUextMemory_st* CUexternalMemory;
typedef struct CUextSemaphore_st* CUexternalSemaphore;

namespace vecto::solid {
struct RenderResult {
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
  std::vector<Pixel> color; // premultiplied radiance + coverage alpha (catcher films: the foreground)
  std::vector<ReceiverLighting> receiver; // catcher films only: per-pixel averages
  std::vector<DenoiserGuide> guides; // normalized first-hit guides
  std::vector<unsigned> sample_counts; // actual paths per pixel, including adaptive films
  std::vector<Pixel> artwork; // Resolved deterministic paint; denoise only color - artwork.
};
// Return false to cancel. Invoked on the rendering/filter worker, never the UI.
using DenoiseProgress = std::function<bool(double)>;
// A dicing planned off the worker for a new view (SG-007): none in flight, still planning, or
// ready for refresh_displacement to swap in.
enum class DicingState { none, planning, ready };
class CpuRenderer {
public:
  explicit CpuRenderer(const Scene&);
  ~CpuRenderer();
  CpuRenderer(const CpuRenderer&) = delete;
  CpuRenderer& operator=(const CpuRenderer&) = delete;
  void update_scene(const Scene&);
  // Displacement (SG-007, cpu_displacement.cpp) for the selected film's camera: as
  // GpuRenderer::refresh_displacement. True when the traced geometry changed: the caller restarts
  // the film (reset).
  bool refresh_displacement(bool wait = false);
  DicingState dicing_state() const;
  std::string displacement_note() const;
  // Worker-only selection. Re-selecting the same key does not restart samples.
  void select_scene(const RenderSceneKey&, const Scene&);
  void release_scene(const RenderSceneKey&);
  // A film started with another `denoise` is discarded: its guide passes are missing.
  void select_film(const RenderFilmKey&, const RayCamera&, unsigned width, unsigned height,
      unsigned resolution_divisor = 1, AdaptiveSampling = {}, bool denoise = true);
  void release_film(const RenderFilmKey&);
  unsigned rebuilt_meshes() const;
  // One persistent team shares the detected CPU budget with its calling worker.
  // A slice yields between complete paths, retaining unfinished sample pixels.
  // `denoise` false allocates no guides or filtered copies; denoise() then throws.
  void reset(const RayCamera&, unsigned width, unsigned height, unsigned resolution_divisor = 1,
             AdaptiveSampling = {}, bool denoise = true);
  bool batch(double budget_ms = 8);
  unsigned samples() const;
  SamplingProgress sampling_progress() const;
  double batch_ms() const;
  std::size_t allocated_bytes() const;
  unsigned threads() const;
  std::span<const DisplayPixel> display() const; // host F16 traced layer (display.hpp)
  RenderResult download() const;
  std::optional<double> denoise(const DenoiseProgress& = {}); // milliseconds, nullopt when cancelled
  RenderResult download_denoised() const; // original coverage with filtered scene-linear passes
  unsigned denoiser_threads() const;
  RenderResult render(const RayCamera&, unsigned width, unsigned height, unsigned samples) const;
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
class GpuRenderer {
public:
  // Uses the CUDA device with `preferred_uuid` when one matches (the presenter's
  // Vulkan device), otherwise device 0.
  GpuRenderer(const Scene&, unsigned width, unsigned height,
              std::optional<std::array<unsigned char,16>> preferred_uuid = std::nullopt);
  // The device of the renderer's CUDA context, for pairing with a Vulkan device.
  std::array<unsigned char,16> device_uuid() const;
  ~GpuRenderer();
  GpuRenderer(const GpuRenderer&) = delete;
  GpuRenderer& operator=(const GpuRenderer&) = delete;
  // Render-worker update: retain pipeline, film, and unchanged local mesh BVHs.
  void update_scene(const Scene&);
  // Displacement (shader-graph.md SG-007, gpu_displacement.cpp): dices the selected scene's
  // displaced meshes for `camera` and the film size. A dicing for a new view is planned off the
  // worker while the current one stays traced; true when this call swapped one in, so the
  // caller restarts accumulation. `wait` (final output) dices for `camera` before returning.
  bool refresh_displacement(const RayCamera&, bool wait = false);
  DicingState dicing_state() const;
  // "Displacement detail limited by memory: 2.6 px" while a dicing is coarsened to fit, else empty.
  std::string displacement_note() const;
  void select_scene(const RenderSceneKey&, const Scene&);
  void release_scene(const RenderSceneKey&);
  // A film started with another `denoise` is discarded: its guide passes are missing.
  void select_film(const RenderFilmKey&, const RayCamera&, unsigned width, unsigned height, AdaptiveSampling = {},
                   bool denoise = true);
  void release_film(const RenderFilmKey&);
  unsigned samples() const;
  // The selected film's resolution: a retained film keeps the divisor it last traced at.
  unsigned resolution_divisor() const;
  unsigned rebuilt_meshes() const;
  unsigned uploaded_textures() const;
  std::uint64_t allocation_count() const; // Native buffers allocated on this render worker (including scratch).
  // Worker-only film resize: retain the context, pipeline and scene acceleration.
  // Resizing restarts accumulation; presentation is resized at the next handoff.
  void resize(unsigned width,unsigned height,bool denoise=true);
  // Divisors 1/2/4 round down to whole pixels, retaining the full film's aspect.
  // Resolution changes require sample zero; downloads contain active pixels.
  // Traces samples `sample`.. and returns how many: a primary film whose active pixels
  // fill only part of the path queue traces up to `sample_limit` in one batch, with
  // adaptive sampling deciding at its start which pixels take part.
  unsigned batch(const RayCamera&, unsigned sample, unsigned resolution_divisor = 1, AdaptiveSampling = {},
      unsigned sample_limit = 1);
  SamplingProgress sampling_progress() const;
  double denoise(); // completed active-resolution samples; GPU milliseconds
  // Worker: snapshot the display into a staging slot on the render stream.
  void publish();
  // Worker presentation of the newest published slot on a separate stream, so it
  // never waits behind sampling that continues on the render stream. GPU -> GPU, no
  // readback. The target is an RGBA16F CUDA array (an imported Vulkan image) at least
  // as large as the returned size. With semaphores, the copy waits for `wait` and
  // signals `signal` on the presentation stream (every signal has exactly one wait).
  // Without a signal, completion is synchronous so the caller can consume the array.
  std::pair<unsigned,unsigned> present_into(CUarray target, unsigned target_width, unsigned target_height,
      CUexternalSemaphore wait = nullptr, CUexternalSemaphore signal = nullptr);
  // Size of the newest published slot (0x0 before the first publish).
  std::pair<unsigned,unsigned> published_size() const;
  // Worker fallback for a Vulkan device that differs from the CUDA device: the newest
  // published slot as host F16 pixels (an explicit download, synchronous on the worker).
  std::pair<unsigned,unsigned> present_host(std::vector<DisplayPixel>& pixels);
  // A Vulkan image imported into this renderer's CUDA context. The mapping is not
  // freed with the memory: release_image() destroys both, mapping first.
  struct ImportedImage {
    CUexternalMemory memory{};
    CUmipmappedArray mapped{};
    CUarray array{};
  };
  // On successful native import, consumes fd and sets it to -1, even if later mapping fails.
  ImportedImage import_image(int& fd, std::size_t bytes, bool dedicated, unsigned width, unsigned height,
                             unsigned array_flags = 0);
  CUexternalSemaphore import_semaphore(int& fd);
  // After this renderer's streams finished with them (synchronizes the presentation
  // stream; render worker only).
  void release_image(ImportedImage&);
  void release_semaphore(CUexternalSemaphore);
  RenderResult download() const; // explicit offline reference/export only
  RenderResult download_denoised() const; // denoised premultiplied colour + coverage; offline only
  std::vector<DisplayPixel> download_display() const; // explicit offline display parity only
  const std::string& device_name() const;
  double batch_ms() const;
  std::size_t allocated_bytes() const;
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::solid
