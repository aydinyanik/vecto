#include "windows_composition_presenter.hpp"
#include "../skia_scene_draw_internal.hpp"
#include "../skia_resource_usage.hpp"
#ifdef VECTO_PRODUCT_SCENE
#include "../skia_color_processor.hpp"
#include "../skia_float_mesh.hpp"
#include "../skia_working_color.hpp"
#include "../skia_playback_cache.hpp"
#include "../skia_motion_line_cache.hpp"
#include "../composition_display_chrome.hpp"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkFont.h"
#include "include/core/SkShader.h"
#endif
#include "composition_proof_scene_draw.hpp"
#include "windows_composition_support.hpp"
#include "windows_shared_context.hpp"
#include <dcomp.h>
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrTypes.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSurface.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <memory>
#include <utility>
namespace vecto::renderer::windows {
namespace {
using Microsoft::WRL::ComPtr;
using vecto::application::GenerationBudget;
using vecto::application::PhysicalSize;
using detail::Generation; using detail::hresult_message;
using detail::pack_luid;
#ifdef VECTO_PRODUCT_SCENE
#endif
constexpr DXGI_FORMAT kSwapChainFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
constexpr std::uint32_t kBufferCount = 3;
constexpr DWORD kRetirementWaitMilliseconds = 250;
GpuTerminalLatch& process_gpu_terminal_latch() noexcept {
  static GpuTerminalLatch latch;
  return latch;
}
}  // namespace
class WindowsCompositionPresenter::Impl final {
 public:
  bool initialize(HWND canvas_hwnd, PhysicalSize initial_size, std::uint64_t hwnd_epoch) {
    (void)shutdown();
    metrics_ = {};
    last_error_.clear();
    rendering_stopped_ = false;
    metrics_.rendering_stopped = false;
    last_signaled_fence_ = 0;
#ifdef VECTO_PRODUCT_SCENE
    material_pipelines_warmed_ = false;
    try {
      vecto::renderer::detail::warm_float_mesh();
      vecto::renderer::detail::warm_color_adjustments();
      vecto::color::Processor output(vecto::color::Direction::working_to_srgb);
      display_processor_ = std::make_unique<vecto::renderer::SkiaColorProcessor>(output);
    } catch (const std::exception& error) { return fail(error.what()); }
#endif
    canvas_hwnd_ = canvas_hwnd;
    metrics_.hwnd_epoch = hwnd_epoch;
    metrics_.hwnd_epochs = 1;
    if (process_gpu_terminal_latch().terminal()) {
      metrics_.process_gpu_terminal = true;
      return fail("process GPU safety latch is terminal after an earlier unknown-safety quarantine");
    }
    if (!canvas_hwnd || initial_size.empty()) {
      return fail("initialize requires a live HWND and non-zero physical extent");
    }
    if (!select_same_output_hardware_adapter() || !create_device_and_queue() ||
        !create_composition_tree()) {
      shutdown_gpu_objects_after_failure();
      return false;
    }
    if (!budget_.begin_staging()) {
      return fail("generation budget rejected initial staging chain");
    }
    staging_ = create_generation(initial_size);
    update_generation_metrics();
    if (!staging_ || !render_and_present(*staging_)) {
      quarantine_staging_if_submitted();
      shutdown_gpu_objects_after_failure();
      return false;
    }
    ++metrics_.content_set_attempts;
    const HRESULT set_content = visual_->SetContent(staging_->swap_chain.Get());
    if (FAILED(set_content)) {
      quarantine_staging_if_submitted();
      return stop_hresult("IDCompositionVisual::SetContent", set_content);
    }
    staging_->submission.content_set();
    ++metrics_.composition_commit_attempts;
    const HRESULT commit = composition_->Commit();
    if (FAILED(commit)) {
      quarantine_staging_if_submitted();
      return stop_hresult("IDCompositionDevice::Commit(initial)", commit);
    }
    staging_->submission.composition_committed();
    if (!budget_.commit_staging()) {
      quarantine_staging_if_submitted();
      return fail("generation budget rejected initial commit");
    }
    active_ = std::move(staging_);
    resize_policy_.committed(initial_size);
    update_generation_metrics();
    return true;
  }
  bool preview_resize(PhysicalSize requested) {
    if (!healthy()) {
      return false;
    }
    const auto action = resize_policy_.observe(requested);
    if (action == vecto::application::PresentationAction::suspend_zero_extent) {
      suspended_ = true;
      return true;
    }
    suspended_ = false;
    if (!active_) {
      return true;
    }
    if (requested == active_->size) {
      return restore_identity_transform();
    }
    const auto preview = retained_frame_aspect_fill(active_->size, requested);
    const D2D_MATRIX_3X2_F transform{preview.scale, 0.0F, 0.0F, preview.scale,
                                     preview.offset_x, preview.offset_y};
    HRESULT result = visual_->SetTransform(transform);
    if (SUCCEEDED(result)) {
      ++metrics_.composition_commit_attempts;
      result = composition_->Commit();
    }
    if (FAILED(result)) {
      return stop_hresult("retain-and-scale composition commit", result);
    }
    visual_scaled_ = true;
    return true;
  }
  bool commit_resize(PhysicalSize requested) {
    if (!healthy()) {
      return false;
    }
    if (requested.empty()) {
      suspend_zero_extent();
      return true;
    }
    suspended_ = false;
    if (device_scale_ > 0.0) {
      logical_width_ = static_cast<double>(requested.width) / device_scale_;
      logical_height_ = static_cast<double>(requested.height) / device_scale_;
      view_changed_ = true;
    }
    if (active_ && requested == active_->size) {
      return restore_identity_transform();
    }
    if (!complete_retirement()) {
      return false;
    }
    if (!budget_.begin_staging()) {
      return fail("generation budget rejected replacement staging chain");
    }
    staging_ = create_generation(requested);
    update_generation_metrics();
    if (!staging_ || !render_and_present(*staging_)) {
      quarantine_staging_if_submitted();
      update_generation_metrics();
      return false;
    }
    const D2D_MATRIX_3X2_F identity{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
    HRESULT result = visual_->SetTransform(identity);
    if (SUCCEEDED(result)) {
      ++metrics_.content_set_attempts;
      result = visual_->SetContent(staging_->swap_chain.Get());
      if (SUCCEEDED(result)) {
        staging_->submission.content_set();
      }
    }
    if (SUCCEEDED(result)) {
      ++metrics_.composition_commit_attempts;
      result = composition_->Commit();
      if (SUCCEEDED(result)) {
        staging_->submission.composition_committed();
      }
    }
    if (FAILED(result)) {
      quarantine_staging_if_submitted();
      update_generation_metrics();
      return stop_hresult("atomic replacement composition commit", result);
    }
    if (!budget_.commit_staging()) {
      quarantine_staging_if_submitted();
      return fail("generation budget rejected replacement commit");
    }
    retiring_ = std::move(active_);
    active_ = std::move(staging_);
    visual_scaled_ = false;
    resize_policy_.committed(requested);
    ++metrics_.resize_commits;
    update_generation_metrics();
    return true;
  }
#include "windows_composition_pacing.inc"
#include "windows_composition_color_sampling.inc"
#include "windows_composition_present_retained.inc"
  bool set_exposure(float stops) {
#ifdef VECTO_PRODUCT_SCENE
    if (!std::isfinite(stops) || stops < -20 || stops > 20) return false;
    if (exposure_stops_ == stops) return true;
    exposure_stops_ = stops;
    return !active_ || !healthy() || suspended_ || present_retained_frame();
#else
    return stops == 0;
#endif
  }
  bool submit(const vecto::core::EvaluatedScene& scene, vecto::core::CanvasCamera camera,
               double logical_width, double logical_height, double device_scale,
               std::optional<vecto::renderer::CanvasOverlay> overlay) {
#ifdef VECTO_PRODUCT_SCENE
    view_changed_ = camera_.pan.x != camera.pan.x || camera_.pan.y != camera.pan.y ||
                    camera_.zoom != camera.zoom || logical_width_ != logical_width ||
                    logical_height_ != logical_height || device_scale_ != device_scale;
    // A completed trajectory changes the display overlay, not the already
    // prepared scene. Reuse its snapshot just as exposure-only presentation does.
    const bool presentation_only = preview_source_ && scene_ == &scene && !view_changed_ && !metrics_.paint_refine_pending &&
        sampled_scene_generation_ == scene.generation &&
        presentation_only_scene_reusable(scene, sampled_scene_identity_, overlay_, overlay);
    scene_ = &scene;
    camera_ = camera;
    logical_width_ = logical_width;
    logical_height_ = logical_height;
    device_scale_ = device_scale;
    overlay_ = std::move(overlay);
    return !active_ || render_and_present(*active_, presentation_only);
#else
    (void)scene;
    return false;
#endif
  }
  void enable_diagnostic_capture(bool enabled) noexcept {
    diagnostic_capture_enabled_ = enabled;
    if (!enabled) diagnostic_frame_.reset();
  }
  std::optional<DiagnosticGpuFrame> consume_diagnostic_frame() {
    return std::exchange(diagnostic_frame_, std::nullopt);
  }
  void suspend_zero_extent() noexcept {
    suspended_ = true;
    const auto ignored = resize_policy_.observe({});
    (void)ignored;
  }
  void simulate_safe_hresult_failure_for_proof() {
    if (healthy()) {
      stop_hresult("WNC-000 non-destructive synthetic HRESULT boundary", E_FAIL);
    }
  }
  [[nodiscard]] PresenterMetrics shutdown() noexcept {
    rendering_stopped_ = true;
    ShutdownHresultAccounting shutdown_hresult;
    if (visual_) {
      ++metrics_.content_set_attempts;
      const HRESULT detach = visual_->SetContent(nullptr);
      shutdown_hresult.record_detach(SUCCEEDED(detach));
      metrics_.shutdown_detach_attempts += shutdown_hresult.detach_attempts;
      metrics_.shutdown_detach_failures += shutdown_hresult.detach_failures;
      if (FAILED(detach) && last_error_.empty()) {
        stop_hresult("IDCompositionVisual::SetContent(shutdown detach)", detach);
      }
    }
    if (composition_) {
      ++metrics_.composition_commit_attempts;
      const HRESULT commit = composition_->Commit();
      shutdown_hresult.record_commit(SUCCEEDED(commit));
      metrics_.shutdown_commit_attempts += shutdown_hresult.commit_attempts;
      metrics_.shutdown_commit_failures += shutdown_hresult.commit_failures;
      if (FAILED(commit) && last_error_.empty()) {
        stop_hresult("IDCompositionDevice::Commit(shutdown detach)", commit);
      }
    }
    const bool completed = wait_for_fence_bounded(last_signaled_fence_) &&
                            all_submitted_work_releasable();
    if (requires_terminal_gpu_quarantine(completed, shutdown_hresult)) {
      quarantine_gpu_state_for_process_lifetime();
      budget_.reset();
      canvas_hwnd_ = nullptr;
      suspended_ = false;
      visual_scaled_ = false;
      update_generation_metrics();
      return metrics_;
    }
    if (context_ && !context_->abandoned()) {
#ifdef VECTO_PRODUCT_SCENE
      text_raster_cache_.clear();
      artwork_tiles_.clear();
#endif
    }
    quarantined_.clear();
    staging_.reset();
    retiring_.reset();
    active_.reset();
    budget_.reset();
    #ifdef VECTO_PRODUCT_SCENE
    sampler_.clear();
    playback_cache_.reset(); preview_source_.reset();
    #endif
    context_.reset();
    shared_.reset();
    visual_.Reset();
    target_.Reset();
    composition_.Reset();
    fence_.Reset();
    fence_event_.reset();
    queue_.Reset();
    device_.Reset();
    output_.Reset();
    adapter_.Reset();
    factory_.Reset();
    canvas_hwnd_ = nullptr;
    suspended_ = false;
    visual_scaled_ = false;
    update_generation_metrics();
    return metrics_;
  }
  [[nodiscard]] bool healthy() const noexcept {
    return !rendering_stopped_ && last_error_.empty() && device_ && context_;
  }
  [[nodiscard]] const std::string& last_error() const noexcept { return last_error_; }
  [[nodiscard]] PresenterMetrics metrics() const noexcept { return metrics_; }
  [[nodiscard]] PresenterResources resources(bool app_textures) const noexcept {
    PresenterResources result;
    if (context_) {
      context_->getResourceCacheUsage(&result.skia_resources, &result.skia_cache_bytes);
      result.skia_cache_limit = context_->getResourceCacheLimit();
      result.skia_purgeable_bytes = context_->getResourceCachePurgeableBytes();
      if (app_textures) { const auto all = skia_resource_bytes(*context_); result.app_texture_bytes = all - std::min(all, result.skia_cache_bytes); }
    }
    ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
    if (adapter_ && SUCCEEDED(adapter_.As(&adapter)) &&
        SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) &&
        SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared))) {
      result.video_memory_available = true;
      result.local_video_bytes = local.CurrentUsage;
      result.local_video_budget = local.Budget;
      result.shared_video_bytes = shared.CurrentUsage;
      DXGI_ADAPTER_DESC1 description{};
      if (SUCCEEDED(adapter_->GetDesc1(&description))) result.video_memory_shared = description.DedicatedVideoMemory == 0;
    }
    return result;
  }
 private:
  bool select_same_output_hardware_adapter() {
    HRESULT result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory_.ReleaseAndGetAddressOf()));
    if (FAILED(result)) {
      return stop_hresult("CreateDXGIFactory2", result);
    }
    const HMONITOR monitor = MonitorFromWindow(canvas_hwnd_, MONITOR_DEFAULTTONEAREST);
    for (UINT adapter_index = 0;; ++adapter_index) {
      ComPtr<IDXGIAdapter1> candidate;
      result = factory_->EnumAdapters1(adapter_index, candidate.ReleaseAndGetAddressOf());
      if (result == DXGI_ERROR_NOT_FOUND) {
        break;
      }
      if (FAILED(result)) {
        return stop_hresult("IDXGIFactory::EnumAdapters1", result);
      }
      ++metrics_.adapters_enumerated;
      DXGI_ADAPTER_DESC1 description{};
      candidate->GetDesc1(&description);
      if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
        ++metrics_.software_adapters_rejected;
        continue;
      }
      for (UINT output_index = 0;; ++output_index) {
        ComPtr<IDXGIOutput> candidate_output;
        result = candidate->EnumOutputs(output_index, candidate_output.ReleaseAndGetAddressOf());
        if (result == DXGI_ERROR_NOT_FOUND) {
          break;
        }
        if (FAILED(result)) {
          return stop_hresult("IDXGIAdapter::EnumOutputs", result);
        }
        ++metrics_.outputs_examined;
        DXGI_OUTPUT_DESC output_description{};
        candidate_output->GetDesc(&output_description);
        if (output_description.Monitor == monitor &&
            SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_11_0,
                                        __uuidof(ID3D12Device), nullptr))) {
          adapter_ = std::move(candidate);
          output_ = std::move(candidate_output);
          metrics_.adapter_luid = pack_luid(description.AdapterLuid);
          return true;
        }
      }
    }
    return fail("no hardware D3D12 adapter drives the canvas output; WARP and cross-adapter paths are forbidden");
  }
  bool create_device_and_queue() {
    std::string error;
    shared_ = shared_canvas_context(*adapter_.Get(), error);
    if (!shared_) {
      return fail(error);
    }
    device_ = shared_->device;
    queue_ = shared_->queue;
    context_ = shared_->context;
    const LUID device_luid = device_->GetAdapterLuid();
    metrics_.device_luid = pack_luid(device_luid);
    metrics_.same_adapter = metrics_.device_luid == metrics_.adapter_luid;
    if (!metrics_.same_adapter) {
      return fail("D3D12 device LUID differs from the output adapter LUID");
    }
    const HRESULT result = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                                IID_PPV_ARGS(fence_.ReleaseAndGetAddressOf()));
    if (FAILED(result)) {
      return stop_hresult("ID3D12Device::CreateFence", result);
    }
    fence_event_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!fence_event_.value) {
      return fail("CreateEventW failed for the bounded D3D12 fence wait");
    }
    return true;
  }
  bool create_composition_tree() {
    HRESULT result = DCompositionCreateDevice(nullptr,
                                              IID_PPV_ARGS(composition_.ReleaseAndGetAddressOf()));
    if (FAILED(result)) {
      return stop_hresult("DCompositionCreateDevice", result);
    }
    // The Skia swap chain is the canvas background. Child HWND overlays (selection
    // handles and the in-place text editor) must remain above this composition tree.
    result = composition_->CreateTargetForHwnd(canvas_hwnd_, FALSE,
                                                 target_.ReleaseAndGetAddressOf());
    if (FAILED(result)) {
      return stop_hresult("IDCompositionDevice::CreateTargetForHwnd", result);
    }
    result = composition_->CreateVisual(visual_.ReleaseAndGetAddressOf());
    if (SUCCEEDED(result)) {
      result = target_->SetRoot(visual_.Get());
    }
    if (SUCCEEDED(result)) {
      ++metrics_.composition_commit_attempts;
      result = composition_->Commit();
    }
    return SUCCEEDED(result) || stop_hresult("DirectComposition root creation", result);
  }
  std::unique_ptr<Generation> create_generation(PhysicalSize size) {
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = size.width;
    description.Height = size.height;
    description.Format = kSwapChainFormat;
    description.Stereo = FALSE;
    description.SampleDesc = {1, 0};
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = kBufferCount;
    description.Scaling = DXGI_SCALING_STRETCH;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    // The canvas is always opaque. Premultiplied alpha let DWM show the desktop
    // through the canvas wherever a driver left alpha at zero (issue #1, hybrid
    // AMD + NVIDIA laptop), so the compositor ignores the alpha channel.
    description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    description.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    ComPtr<IDXGISwapChain1> base_chain;
    const HRESULT creation = factory_->CreateSwapChainForComposition(
        queue_.Get(), &description, nullptr, base_chain.ReleaseAndGetAddressOf());
    if (FAILED(creation)) {
      stop_hresult("IDXGIFactory2::CreateSwapChainForComposition", creation);
      return nullptr;
    }
    auto generation = std::make_unique<Generation>();
    generation->id = ++metrics_.generation;
    generation->size = size;
    if (FAILED(base_chain.As(&generation->swap_chain))) {
      fail("composition swap chain does not expose IDXGISwapChain3");
      return nullptr;
    }
    const HRESULT maximum_latency = generation->swap_chain->SetMaximumFrameLatency(playback_pacing_ ? 2 : 1);
    generation->present_slot.reset(generation->swap_chain->GetFrameLatencyWaitableObject());
    if (FAILED(maximum_latency) || !generation->present_slot.value) {
      fail("composition swap chain does not expose bounded production present-slot pacing");
      return nullptr;
    }
    generation->buffers.reserve(kBufferCount);
    generation->targets.reserve(kBufferCount);
    generation->surfaces.reserve(kBufferCount);
    for (std::uint32_t index = 0; index < kBufferCount; ++index) {
      ComPtr<ID3D12Resource> buffer;
      const HRESULT get_buffer = generation->swap_chain->GetBuffer(
          index, IID_PPV_ARGS(buffer.ReleaseAndGetAddressOf()));
      if (FAILED(get_buffer)) {
        stop_hresult("IDXGISwapChain::GetBuffer", get_buffer);
        return nullptr;
      }
      GrD3DTextureResourceInfo resource_info(buffer.Get(), nullptr,
                                             D3D12_RESOURCE_STATE_PRESENT,
                                             kSwapChainFormat, 1, 1,
                                             DXGI_STANDARD_MULTISAMPLE_QUALITY_PATTERN);
      auto target = GrBackendRenderTargets::MakeD3D(
          static_cast<int>(size.width), static_cast<int>(size.height), resource_info);
      auto surface = SkSurfaces::WrapBackendRenderTarget(
          context_.get(), target, kTopLeft_GrSurfaceOrigin, kBGRA_8888_SkColorType,
          nullptr, nullptr);
      if (!target.isValid() || !surface) {
        fail("Skia Ganesh could not wrap a D3D12 composition back buffer");
        return nullptr;
      }
      generation->buffers.push_back(std::move(buffer));
      generation->targets.push_back(std::move(target));
#ifdef VECTO_PRODUCT_SCENE
      auto working = make_working_surface(static_cast<int>(size.width), static_cast<int>(size.height));
      if (!working) { fail("Floating linear working surface unavailable"); return nullptr; }
      generation->working_surfaces.push_back(std::move(working));
#endif
      generation->surfaces.push_back(std::move(surface));
    }
    metrics_.swap_chain_buffer_count =
        static_cast<std::uint32_t>(generation->buffers.size());
#ifdef VECTO_PRODUCT_SCENE
    generation->damage_planner.reset(kBufferCount);
#endif
    return generation;
  }
  #include "windows_composition_scene_render.inc"
  bool render_and_present(Generation& generation, bool presentation_only = false) {
    if (rendering_stopped_ || !context_ || context_->abandoned()) {
      return fail("render requested after the GPU path stopped");
    }
    const UINT index = generation.swap_chain->GetCurrentBackBufferIndex();
    if (index >= generation.surfaces.size()) {
      return fail("swap chain returned an invalid back-buffer index");
    }
    const vecto::renderer::RenderCacheScope caches(shared_->caches);
    SkCanvas* canvas = generation.surfaces[index]->getCanvas();
    // Explicit diagnostic opt-in, read once; ordinary frames start no stage timers.
    static const bool stage_timings_enabled = [] {
      wchar_t value[2]{};
      return GetEnvironmentVariableW(L"VECTO_RENDER_STAGE_TIMINGS", value, 2) == 1 && value[0] == L'1';
    }();
    static const bool motion_line_timings_enabled = [] {
      wchar_t value[2]{};
      return GetEnvironmentVariableW(L"VECTO_MOTION_LINE_TIMINGS", value, 2) == 1 && value[0] == L'1';
    }();
    // Process-start diagnostic control: compare identical gestures in the same
    // executable using the existing transient joined builder, without timers.
    static const bool motion_line_cache_disabled = [] {
      wchar_t value[2]{};
      return GetEnvironmentVariableW(L"VECTO_DISABLE_MOTION_LINE_CACHE", value, 2) == 1 && value[0] == L'1';
    }();
    metrics_.last_render_stages = {};
    auto& stages = metrics_.last_render_stages;
    stages.enabled = stage_timings_enabled;
    stages.motion_line_attribution_enabled = stage_timings_enabled && motion_line_timings_enabled;
#ifdef VECTO_PRODUCT_SCENE
    if (!material_pipelines_warmed_) {
      vecto::renderer::detail::warm_material_pipelines(*canvas);
      material_pipelines_warmed_ = true;
    }
    if (scene_) {
      if (!presentation_only || !preview_source_) {
        RenderStageTimer timer(stage_timings_enabled ? &stages.prepare_ms : nullptr);
        prepare_product_frame(generation, index);
      }
      else { ++metrics_.presentation_only_frames; metrics_.last_renderer_duration_ms = 0; }
      if (playback_pacing_ && generation.present_slot.value && !wait_on_present_slot(generation)) return false;
      {
        RenderStageTimer timer(stage_timings_enabled ? &stages.display_ms : nullptr);
    SkPaint display; display.setDither(true);
        display.setBlendMode(SkBlendMode::kSrc);
        display.setShader(display_processor_->shader(preview_source_, exposure_stops_));
        canvas->drawPaint(display);
        ::vecto::renderer::draw_display_chrome(*canvas, *scene_, camera_,
            overlay_ ? &*overlay_ : nullptr, logical_width_, logical_height_, device_scale_,
            generation.size);
      }
      metrics_.last_overlay_duration_ms = 0.0;
      metrics_.overlay_refine_pending = false;
      if (overlay_) {
        const auto overlay_start = std::chrono::steady_clock::now();
        vecto::renderer::draw_canvas_overlay(
            *canvas, *overlay_, *scene_, generation.size.width, generation.size.height,
            camera_, logical_width_, logical_height_, device_scale_,
            stage_timings_enabled ? &stages : nullptr,
            motion_line_cache_disabled ? nullptr : &motion_line_cache_,
            &metrics_.overlay_refine_pending);
        metrics_.last_overlay_duration_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - overlay_start).count();
      }
      if (diagnostic_capture_enabled_) {
        DiagnosticGpuFrame frame;
        frame.width = generation.size.width;
        frame.height = generation.size.height;
        frame.bgra_pixels.resize(static_cast<std::size_t>(frame.width) * frame.height * 4U);
        const auto info = SkImageInfo::Make(
            static_cast<int>(frame.width), static_cast<int>(frame.height),
            kBGRA_8888_SkColorType, kPremul_SkAlphaType);
        if (generation.surfaces[index]->readPixels(
                info, frame.bgra_pixels.data(),
                static_cast<std::size_t>(frame.width) * 4U, 0, 0)) {
          frame.hash = 1469598103934665603ULL;
          for (const auto byte : frame.bgra_pixels) {
            frame.hash ^= byte;
            frame.hash *= 1099511628211ULL;
          }
          diagnostic_frame_ = std::move(frame);
        }
      }

    } else {
#endif
      draw_composition_proof_scene(*canvas, generation.size);
#ifdef VECTO_PRODUCT_SCENE
    }
#endif
    {
      RenderStageTimer timer(stage_timings_enabled ? &stages.flush_ms : nullptr);
      context_->flushAndSubmit(generation.surfaces[index].get());
    }
#ifdef VECTO_PRODUCT_SCENE
    // Raster coverage is reused only across duplicate owners in this submitted frame.
    // Release snapshots after submission so Ganesh can recycle their textures within
    // its bounded resource cache instead of retaining one texture per streamed size.
    text_raster_cache_.clear();
#endif
    generation.submission.submitted();
    ++metrics_.gpu_submissions;
    const std::uint64_t fence_value = ++last_signaled_fence_;
    const HRESULT signal = queue_->Signal(fence_.Get(), fence_value);
    if (FAILED(signal)) {
      return stop_hresult("ID3D12CommandQueue::Signal", signal);
    }
    if (!generation.submission.fenced(fence_value)) {
      return fail("submitted generation rejected its non-zero queue fence");
    }
    ++metrics_.fence_signals;
    if (context_->isDeviceLost() || context_->abandoned()) {
      return fail("Skia Ganesh reported a lost or abandoned D3D12 context");
    }
    ++metrics_.present_attempts;
    // DirectComposition performs the monitor-synchronous composition. Present(1)
    // additionally throttles this composition swap chain to DXGI's nominal cadence
    // (commonly 60 Hz even on a high-refresh desktop), making pointer motion visibly
    // quantized. Interval zero publishes the newest buffer immediately; maximum frame
    // latency one still bounds the queue and DWM presents it at the monitor cadence.
    constexpr UINT present_interval = 0;
    HRESULT present;
    {
      RenderStageTimer timer(stage_timings_enabled ? &stages.present_ms : nullptr);
      present = generation.swap_chain->Present(present_interval, 0);
    }
    if (FAILED(present)) {
      return stop_hresult("IDXGISwapChain::Present", present);
    }
    generation.submission.presented();
    ++metrics_.frames_presented;
    return true;
  }
  bool complete_retirement() {
    if (!retiring_) {
      return true;
    }
    if (!wait_for_fence_bounded(retiring_->submission.fence_value())) {
      return fail("retiring composition generation exceeded the bounded GPU wait");
    }
    retiring_.reset();
    budget_.retire_completed();
    update_generation_metrics();
    return true;
  }
  bool restore_identity_transform() {
    if (!visual_scaled_) {
      return true;
    }
    const D2D_MATRIX_3X2_F identity{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
    HRESULT result = visual_->SetTransform(identity);
    if (SUCCEEDED(result)) {
      ++metrics_.composition_commit_attempts;
      result = composition_->Commit();
    }
    if (FAILED(result)) {
      return stop_hresult("restore identity composition transform", result);
    }
    visual_scaled_ = false;
    return true;
  }
#include "windows_composition_presenter_lifecycle.inc"
  void shutdown_gpu_objects_after_failure() noexcept {
    if (!wait_for_fence_bounded(last_signaled_fence_) || !all_submitted_work_releasable()) {
      quarantine_gpu_state_for_process_lifetime();
      budget_.reset();
      update_generation_metrics();
      return;
    }
    if (context_) {
#ifdef VECTO_PRODUCT_SCENE
      text_raster_cache_.clear();
      artwork_tiles_.clear();
#endif
    }
    quarantined_.clear();
    staging_.reset();
    active_.reset();
    retiring_.reset();
    budget_.reset();
    #ifdef VECTO_PRODUCT_SCENE
    sampler_.clear();
    playback_cache_.reset(); preview_source_.reset();
    #endif
    context_.reset();
    shared_.reset();
    visual_.Reset();
    target_.Reset();
    composition_.Reset();
    fence_.Reset();
    fence_event_.reset();
    queue_.Reset();
    device_.Reset();
    output_.Reset();
    adapter_.Reset();
    factory_.Reset();
    update_generation_metrics();
  }
  void update_generation_metrics() noexcept {
    metrics_.active_generations = active_ ? 1U : 0U;
    metrics_.staging_generations = staging_ ? 1U : 0U;
    metrics_.retiring_generations = retiring_ ? 1U : 0U;
    metrics_.peak_active_generations =
        std::max(metrics_.peak_active_generations, metrics_.active_generations);
    metrics_.peak_staging_generations =
        std::max(metrics_.peak_staging_generations, metrics_.staging_generations);
    metrics_.peak_retiring_generations =
        std::max(metrics_.peak_retiring_generations, metrics_.retiring_generations);
    metrics_.peak_total_generations =
        std::max(metrics_.peak_total_generations,
                 metrics_.active_generations + metrics_.staging_generations +
                     metrics_.retiring_generations);
    metrics_.rendering_stopped = !last_error_.empty();
  }
  HWND canvas_hwnd_{};
  ComPtr<IDXGIFactory6> factory_;
  ComPtr<IDXGIAdapter1> adapter_;
  ComPtr<IDXGIOutput> output_;
  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> queue_;
  ComPtr<ID3D12Fence> fence_;
  EventHandle fence_event_;
  ComPtr<IDCompositionDevice> composition_;
  ComPtr<IDCompositionTarget> target_;
  ComPtr<IDCompositionVisual> visual_;
  std::shared_ptr<SharedD3DContext> shared_;  // Owns device_, queue_ and context_.
  sk_sp<GrDirectContext> context_;
#ifdef VECTO_PRODUCT_SCENE
  vecto::renderer::TextRasterCache text_raster_cache_;
  vecto::renderer::RetainedAppearanceCache retained_appearance_cache_;
  vecto::renderer::ArtworkTileCache artwork_tiles_;
  vecto::renderer::RetainedScopeIdentities scope_identities_;
  vecto::renderer::MotionLineCache motion_line_cache_;
  vecto::renderer::SkiaPlaybackCache playback_cache_;
#endif
  std::unique_ptr<Generation> active_;
  std::unique_ptr<Generation> staging_;
  std::unique_ptr<Generation> retiring_;
  std::vector<std::unique_ptr<Generation>> quarantined_;
  vecto::application::CompositionResizePolicy resize_policy_;
  GenerationBudget budget_;
  PresenterMetrics metrics_;
  std::uint64_t last_signaled_fence_{};
  std::string last_error_;
  bool rendering_stopped_{true};
  bool diagnostic_capture_enabled_{};
  std::optional<DiagnosticGpuFrame> diagnostic_frame_;
#ifdef VECTO_PRODUCT_SCENE
  const vecto::core::EvaluatedScene* scene_{};
  vecto::core::CanvasCamera camera_{};
  std::optional<vecto::renderer::CanvasOverlay> overlay_;
  bool material_pipelines_warmed_{};
  bool playback_pacing_{};
  std::unique_ptr<vecto::renderer::SkiaColorProcessor> display_processor_;
  sk_sp<SkImage> preview_source_;
  float exposure_stops_{};
#endif
#include "windows_composition_presenter_members.inc"
};
#include "windows_composition_presenter_api.inc"
