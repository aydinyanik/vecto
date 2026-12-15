#include "linux_composition_presenter.hpp"
#include "presenter_interaction_trace.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "../skia_refinement_yield.hpp"
#include "../particles_3d_draw.hpp"
#include "linux_acquire_timeout.hpp"
#include "linux_presenter_log.hpp"
#include "linux_presenter_resources.hpp"
#include <cstdio>
#include "../skia_playback_cache.hpp"
#include "vecto/core/playback_cache_scene.hpp"
// PhysicsFamily::install_physics_bake defaults a vector of these (MSVC instantiates it).
#include "vecto/core/physics_bake_intent.hpp"
#include "../skia_scene_draw_internal.hpp"
#include "../skia_color_processor.hpp"
#include "../skia_float_mesh.hpp"
#include "../skia_display_transform.hpp"
#include "../skia_proof_transform.hpp"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkTileMode.h"
#include "../skia_color_sample_readback.hpp"
#include "../composition_display_chrome.hpp"
#include "../canvas_view_presentation.hpp"
#include "../skia_adapter_conversions.hpp"
#include "../skia_motion_line_cache.hpp"
#include "../motion_path_scene_reuse.hpp"
#include "../skia_artwork_tiles.hpp"
#include "../skia_effect_render_budget.hpp"
#include "../skia_navigation_stand_in.hpp"
#include "../retained_scope_identities.hpp"
#include "../skia_resource_usage.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPaint.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkShader.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkBackendSemaphore.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "linux_vulkan_context.hpp"
#include "linux_hdr_output.hpp"
#if defined(_WIN32)
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
using Display = void;  // Windows canvases have no X11 connection.
#else
#include <wayland-client.h>
#define VK_USE_PLATFORM_XLIB_KHR
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <vulkan/vulkan.h>
#include <X11/Xlib.h>
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <limits>
#include <thread>
#include <utility>

namespace vecto::renderer::linux_platform {
namespace {
using application::PhysicalSize;
constexpr std::uint64_t gpu_timeout_ns = 250'000'000;
// Swapchain replacement must outlast legitimately heavy effect frames (close to a
// second on large rasters were measured); only a hung GPU reaches this limit.
constexpr std::uint64_t drain_timeout_ns = 10'000'000'000;
std::atomic_bool terminal_latch{};
}
class LinuxCompositionPresenter::Impl final {
 public:
  struct Generation { PhysicalSize size; };
  Display* display_{};
  // Copies of the shared context's handles; shared_ owns them.
  std::shared_ptr<SharedVulkanContext> shared_;
  VkInstance instance_{};
  VkPhysicalDevice physical_{};
  bool memory_budget_available_{};
  VkDevice device_{};
  VkQueue queue_{};
  std::uint32_t family_{};
  VkSurfaceKHR native_surface_{};
  VkSwapchainKHR swapchain_{};
  PresentationFeedback feedback_;
  std::vector<VkSemaphore> rendered_;
  // Interaction keeps one frame in flight and never blocks the UI thread on it:
  // while that frame or a swapchain image is still busy, the present is deferred
  // and retried with the newest scene. XWayland and other compositors release
  // images at their own pace; waiting there queued input for seconds. Playback
  // keeps two: a slot's fence is waited on just before its next acquire, so
  // recording a frame overlaps the GPU work and presentation of the previous one.
  using FrameSlot = PresenterFrameSlot;
  std::array<FrameSlot,2> frames_{};
  std::array<VkFence,2> present_fences_{};
  std::array<bool,2> presentation_fence_pending_{};
  VkResult wait_present(std::size_t index, std::uint64_t timeout) noexcept {
    if (!presentation_fence_pending_[index]) return VK_SUCCESS;
    const auto result = vkWaitForFences(device_, 1, &present_fences_[index], VK_TRUE, timeout);
    if (result == VK_SUCCESS || result == VK_ERROR_DEVICE_LOST) {
      presentation_fence_pending_[index] = false;
    }
    return result;
  }
  void retire_presentations() noexcept {
    // Shutdown must finish before Qt releases the native window. An uncertain
    // presentation cannot be made safe by retaining only this Impl.
    for (std::size_t index = 0; index < present_fences_.size(); ++index) {
      for (;;) {
        const auto result = wait_present(index, std::numeric_limits<std::uint64_t>::max());
        if (result == VK_SUCCESS) break;
        if (result == VK_ERROR_DEVICE_LOST) {
          terminal_latch.store(true);
          break;
        }
        // Do not release native ownership after a timeout or transient wait error.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
  }
  std::size_t frame_{};
  bool playback_pacing_{};ParticleViewport particle_viewport_;
  bool present_pending_{}, deferred_redraw_{}, retrying_{};
  std::uint64_t minimum_acquire_timeout_{};
  std::function<void()> present_deferred_;
  bool material_pipelines_warmed_{};
  bool view_changed_{true};
  bool stopped_{}, suspended_{}, capture_{}, quarantined_{};
  VkFormat format_{};
  LinuxHdrOutput hdr_; std::unique_ptr<WaylandPlaybackHeartbeat> heartbeat_;  // Wayland only
  VkPresentModeKHR present_mode_{VK_PRESENT_MODE_FIFO_KHR};
  bool surface_maintenance_{}, swapchain_maintenance_{}, retained_resize_{};
  PhysicalSize maximum_extent_{};
  bool interactive_resize_{};
  Generation generation_{};
  PhysicalSize presentation_extent_{};
  sk_sp<GrDirectContext> context_;
  std::vector<sk_sp<SkSurface>> surfaces_;
  sk_sp<SkSurface> working_;
  bool composed_image_{};
  SceneDamagePlanner damage_planner_;
  ArtworkTileCache artwork_tiles_;
  RetainedScopeIdentities scope_identities_;
  PhysicalSize planned_extent_{};
  bool retained_reset_{};  // the last draw left provisional or unrefined pixels
  std::optional<std::chrono::steady_clock::time_point> fill_wait_;  // since a frame first waited for the fill
  sk_sp<SkImage> preview_source_;
  // Show-first navigation: a pan or zoom renders its missing effect rasters over several
  // frames and shows the last sharp picture, moved to the new view, until they are there.
  struct SharpPreview final {
    std::uint32_t image{};  // preview_source_'s id while it is that sharp frame
    NavigationStandIn::View view{};
  };
  std::optional<SharpPreview> sharp_preview_;
  NavigationStandIn stand_in_;
  EffectRenderBudget navigation_budget_;
  std::optional<NavigationStandIn::View> budget_view_;  // view of the budget's passes so far
  bool navigation_submit_{};  // the canvas announced the next scene as a pan or zoom
  // Final refinement (skia_refinement_yield.hpp): the canvas announced the next scene as the Final
  // picture of the one shown. Frames of that scene generation yield to input; an abandoned one keeps
  // the shown picture and tells the canvas, which asks again once input rests.
  bool refinement_next_{};
  std::optional<std::uint64_t> refinement_generation_;
  std::function<void()> refinement_abandoned_;
  std::chrono::steady_clock::time_point last_navigation_{};
  // Smooth first: while pans or zoom steps keep arriving, frames draw the stand-in only. The
  // missing rasters render once the view has rested this long.
  bool view_moving() const {
    return std::chrono::steady_clock::now() - last_navigation_ < std::chrono::milliseconds(100);
  }
  DatamoshReplays presented_replays_; // simulated content shown by preview_source_
  SkiaPlaybackCache playback_cache_;
  std::unique_ptr<SkiaColorProcessor> display_processor_;
  std::unique_ptr<SkiaDisplayTransform> monitor_transform_;  // Replaces display_processor_ when set.
  std::unique_ptr<SkiaProofTransform> proof_transform_;  // Working -> proofed working, before display.
  TextRasterCache text_cache_;
  RetainedAppearanceCache appearance_cache_;
  MotionLineCache motion_cache_;
  std::optional<core::EvaluatedScene> owned_scene_;
  core::PlaybackValue scene_lease_;
  const core::EvaluatedScene* scene_{};
  const core::EvaluatedScene* source_scene_{};  // Identity only; scene_ owns the snapshot.
  core::CanvasCamera camera_;
  // Display-only view rotation; the working image stays unrotated (canvas_view_presentation.hpp).
  core::CanvasViewRotation rotation_{};
  bool rotation_settled_{true};
  std::optional<CanvasOverlay> overlay_;
  std::shared_ptr<TracedLayer> traced_;
  std::uint64_t layer_identity_{};
  std::vector<Layer3DPresentationStamp> layer_stamps_;
  double logical_width_{}, logical_height_{}, device_scale_{1};
  float exposure_stops_{};
  PresenterMetrics metrics_;
  std::string last_error_;
  std::optional<DiagnosticGpuFrame> diagnostic_;
  bool fail(std::string error) {
    log_presenter_failure(error, shared_.get());
    last_error_ = std::move(error); stopped_ = true; metrics_.rendering_stopped = true;
    return false;
  }
  bool check(VkResult result, const char* operation) {
    if (result == VK_SUCCESS) return true;
    if (result == VK_ERROR_DEVICE_LOST) terminal_latch.store(true);
    return fail(std::string(operation) + " failed (VkResult " + std::to_string(result) + ")");
  }
  bool healthy() const { return context_ && !stopped_ && !terminal_latch.load(); }
  // Skia drops a whole frame when the GPU cannot allocate one of its images, and stays
  // usable afterwards. Give back the GPU memory this presenter can release, rebuild the
  // swapchain (its acquired image never received the frame) and draw the frame once more.
  // A lost device, or a second failure in a row, stops the renderer as before.
  bool recover_presentation(bool retry) {
    constexpr const char* message = "Skia Vulkan presentation submission failed";
    if (!retry || context_->isDeviceLost()) return fail(message);
    if (!drain()) return false;
    // None of the dropped frame's draws ran, yet every raster it added to a cache counts
    // as drawn there: tiles, effect and text rasters, uploaded images. Kept, they come
    // back as unrendered (black) images in the redraw and in later frames.
    playback_cache_.reset();
    artwork_tiles_.drop_failed_frame(); scope_identities_.clear(); text_cache_.clear(); appearance_cache_.clear();
    shared_->caches.clear();
    context_->checkAsyncWorkCompletion();
    context_->purgeUnlockedResources(GrPurgeResourceOptions::kAllResources);
    // Effects that test this flag after their own submit must not see this frame's failure.
    (void)context_->oomed();
    const auto size = presentation_extent_;
    generation_.size = {};
    if (!resize(size)) return healthy() ? fail(message) : false;
    return render(true, false);
  }
  bool wait_frames(const char* operation) {
    return check(wait_gpu_frames(device_,frames_,gpu_timeout_ns),operation);
  }
  // Non-blocking for interaction: completes finished frames, never waits.
  bool slot() { return healthy() && (playback_pacing_ || poll_frames()); }
  bool poll_frames() {
    const auto status=poll_gpu_frames(device_,frames_);
    return status==VK_NOT_READY || check(status,"Frame slot poll");
  }
  // True while a playback fill unit is still on the GPU. Bounded: a unit whose completion is
  // never reported must not hold the canvas.
  bool fill_on_gpu() {
    if (playback_cache_.fill_in_flight()) context_->checkAsyncWorkCompletion();  // reports finished units
    if (!playback_cache_.fill_in_flight()) {
      fill_wait_.reset();
      return false;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!fill_wait_) fill_wait_ = now;
    return now - *fill_wait_ < std::chrono::seconds(2);
  }
  // The scene and view are already stored; present them once the slot frees.
  // `reason` for the interaction trace: 1 previous frame on the GPU, 2 playback fill on the GPU,
  // 3 stand-in shown while the view moves, 4 frame slot fence, 5 presentation slot, 6 swapchain
  // image not ready, 0 other.
  bool defer_present(bool redraw, int reason = 0) {
    if (core::interaction_trace_enabled()) core::interaction_trace("DEFER", "reason=%d fill_on_gpu=%d", reason, int(fill_on_gpu()));
    deferred_redraw_ = deferred_redraw_ || redraw;
    if (!present_pending_) { present_pending_ = true; if (present_deferred_) present_deferred_(); }
    return true;
  }
  bool drain() {
    if (!device_ || !queue_ || !frames_[0].fence) return true;
    if (context_) { context_->flush(); if (!context_->submit(GrSyncCpu::kNo)) return fail("Skia Vulkan submission failed"); }
    if (!check(wait_gpu_frames(device_,frames_,drain_timeout_ns),"GPU completion wait")) return false;
    // Without present fences, rendered_[index] is reused only after reacquiring
    // that image. Drain the queue before releasing resources, never per frame.
    if (!swapchain_maintenance_ && swapchain_) {
      return check(vkQueueWaitIdle(queue_), "Drain Vulkan presentation queue");
    }
    // The queue is shared with the other canvas windows; fence everything submitted so far.
    auto& frame = frames_[0];
    if (!check(vkResetFences(device_,1,&frame.fence),"Reset completion fence")) return false;
    VkSubmitInfo submit{};
    submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    if (!check(vkQueueSubmit(queue_,1,&submit,frame.fence),"Queue completion fence")) return false;
    frame.pending = true;
    if (!check(wait_gpu_frame(device_,frame,drain_timeout_ns),"GPU drain")) return false;
    for (std::size_t index = 0; index < present_fences_.size(); ++index) {
      if (!check(wait_present(index, drain_timeout_ns), "Presentation completion wait")) return false;
    }
    return true;
  }
  bool initialize(const LinuxNativeCanvas& canvas, PhysicalSize size, std::uint64_t epoch) {
    metrics_={}; last_error_.clear(); stopped_=false; suspended_=false;
    present_pending_=false; deferred_redraw_=false;
    view_changed_=true;
    metrics_.hwnd_epoch=epoch; metrics_.hwnd_epochs=1;
    if (!canvas.valid() || size.empty()) return fail("A live native canvas and nonzero size are required");
    if (terminal_latch.load()) return fail("Vulkan GPU process is terminal after an earlier device failure");
#if !defined(_WIN32)
    if (!canvas.wayland()) {
      display_=XOpenDisplay(nullptr);
      if (!display_) return fail("Vecto Vulkan requires an X11 display or a native Wayland canvas");
    }
#endif
    std::string error;
    shared_=shared_canvas_context(error);
    if (!shared_) return fail(error);
    instance_=shared_->instance; physical_=shared_->physical; device_=shared_->device;
    queue_=shared_->queue; family_=shared_->family; context_=shared_->context;
    memory_budget_available_=shared_->memory_budget;
    surface_maintenance_=shared_->surface_maintenance; swapchain_maintenance_=shared_->swapchain_maintenance;
    metrics_.adapters_enumerated=shared_->adapter.enumerated;
    metrics_.software_adapters_rejected=shared_->adapter.software_rejected;
    metrics_.adapter_luid=shared_->adapter.luid;
#if defined(_WIN32)
    if (!canvas.win32()) return fail("Vecto Vulkan on Windows requires a native canvas window");
    VkWin32SurfaceCreateInfoKHR surface_info{};
    surface_info.sType=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    surface_info.hinstance=GetModuleHandleW(nullptr);
    surface_info.hwnd=static_cast<HWND>(canvas.win32_window);
    if (!check(vkCreateWin32SurfaceKHR(instance_,&surface_info,nullptr,&native_surface_),"Create Win32 Vulkan surface")) return false;
#else
    if (canvas.wayland()) {
      VkWaylandSurfaceCreateInfoKHR surface_info{};
      surface_info.sType=VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
      surface_info.display=static_cast<wl_display*>(canvas.wayland_display);
      surface_info.surface=static_cast<wl_surface*>(canvas.wayland_surface);
      if (!check(vkCreateWaylandSurfaceKHR(instance_,&surface_info,nullptr,&native_surface_),"Create Wayland Vulkan surface")) return false;
    } else {
      VkXlibSurfaceCreateInfoKHR surface_info{};
      surface_info.sType=VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
      surface_info.dpy=display_; surface_info.window=static_cast<Window>(canvas.x11_window);
      if (!check(vkCreateXlibSurfaceKHR(instance_,&surface_info,nullptr,&native_surface_),"Create X11 Vulkan surface")) return false;
    }
#endif
    minimum_acquire_timeout_=minimum_acquire_timeout(physical_,canvas);
    VkBool32 present{};
    if (!check(vkGetPhysicalDeviceSurfaceSupportKHR(physical_,family_,native_surface_,&present),"Query presentation support")) return false;
    if (!present) return fail("The shared Vulkan graphics queue cannot present to this canvas");
    std::uint32_t count{};
    if (!check(vkGetPhysicalDeviceSurfacePresentModesKHR(physical_,native_surface_,&count,nullptr),"Query present modes")) return false;
    std::vector<VkPresentModeKHR> modes(count);
    if (!check(vkGetPhysicalDeviceSurfacePresentModesKHR(physical_,native_surface_,&count,modes.data()),"Read present modes")) return false;
    // Mailbox replaces queued, obsolete frames without tearing. FIFO can make
    // independent native canvases wait in sequence during the same UI resize.
    present_mode_=!feedback_.enabled() && std::find(modes.begin(),modes.end(),VK_PRESENT_MODE_MAILBOX_KHR)!=modes.end()
        ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
    for (auto& frame : frames_) {
      VkFenceCreateInfo fence_info{};
      fence_info.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      if (!check(vkCreateFence(device_,&fence_info,nullptr,&frame.fence),"Create GPU fence")) return false;
      const auto index = static_cast<std::size_t>(&frame - frames_.data());
      if (swapchain_maintenance_ &&
          !check(vkCreateFence(device_, &fence_info, nullptr, &present_fences_[index]),
                 "Create presentation fence")) return false;
      VkSemaphoreCreateInfo semaphore_info{};
      semaphore_info.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      if (!check(vkCreateSemaphore(device_,&semaphore_info,nullptr,&frame.acquired),"Create acquire semaphore")) return false;
    }
    // Compile common effects now instead of on their first interactive use.
    material_pipelines_warmed_=false;
    try {
      detail::warm_float_mesh(); detail::warm_color_adjustments();
      display_processor_=std::make_unique<SkiaColorProcessor>(color::Processor(color::Direction::working_to_srgb));
      hdr_.attach(canvas); heartbeat_=WaylandPlaybackHeartbeat::create(static_cast<wl_display*>(canvas.wayland_display),static_cast<wl_surface*>(canvas.wayland_surface));
    }
    catch (const std::exception& error) { return fail(error.what()); }
    metrics_.same_adapter=true; metrics_.device_luid=metrics_.adapter_luid;
    return resize(size) && (!scene_ || render(true));
  }
#include "linux_composition_resize.inc"
  bool resize(PhysicalSize size) {
    if (!healthy() || size.empty()) return false;
    interactive_resize_=false;
    if (swapchain_ && (size==generation_.size || (retained_resize_ && fits_capacity(size) &&
        generation_.size.width<=2*reserved_extent(size).width &&
        generation_.size.height<=2*reserved_extent(size).height))) {
      presentation_extent_=size; suspended_=false; return true;
    }
    if (!drain()) return false;
    invalidate_color_samples(); preview_source_.reset(); working_.reset(); surfaces_.clear();
    for (auto semaphore : rendered_) {
      vkDestroySemaphore(device_, semaphore, nullptr);
    }
    rendered_.clear();
    VkSurfaceCapabilitiesKHR caps{};
    if (!check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_,native_surface_,&caps),"Query surface capabilities")) return false;
    std::uint32_t count{};
    if (!check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_,native_surface_,&count,nullptr),"Query surface formats")) return false;
    std::vector<VkSurfaceFormatKHR> formats(count);
    if (!check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_,native_surface_,&count,formats.data()),"Read surface formats")) return false;
    const auto find_format=[&](VkFormat format,VkColorSpaceKHR space) {
      return std::find_if(formats.begin(),formats.end(),[&](auto f) { return f.format==format && f.colorSpace==space; });
    };
    auto selected=find_format(VK_FORMAT_B8G8R8A8_UNORM,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    if (selected==formats.end()) return fail("Vulkan display does not support managed BGRA8 UNORM presentation");
    // HDR-001: FP16 scRGB. A WSI exposing extended linear sRGB (Windows, some
    // Wayland drivers) tags the surface itself; otherwise the untagged FP16
    // format is tagged through Wayland.
    bool hdr=false, tag_surface=false;
    if (hdr_.wanted()) {
      auto scrgb=find_format(VK_FORMAT_R16G16B16A16_SFLOAT,VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT);
      if (scrgb==formats.end() && hdr_.can_tag_surface()) {
        scrgb=find_format(VK_FORMAT_R16G16B16A16_SFLOAT,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
        tag_surface=true;
      }
      if (scrgb!=formats.end()) { selected=scrgb; hdr=true; }
    }
    if (!hdr_.negotiated(hdr,tag_surface,hdr_.wanted() && !hdr ? "the GPU offers no FP16 scRGB swapchain" : nullptr))
      return fail("Wayland color management connection failed");
    format_=selected->format;
    VkExtent2D extent=caps.currentExtent;
    if (extent.width==std::numeric_limits<std::uint32_t>::max()) extent={
      std::clamp(size.width,caps.minImageExtent.width,caps.maxImageExtent.width),
      std::clamp(size.height,caps.minImageExtent.height,caps.maxImageExtent.height)};
    if (!extent.width || !extent.height) { suspended_=true; return true; }
    const PhysicalSize viewport{extent.width,extent.height};
    VkSwapchainPresentScalingCreateInfoEXT scaling{};
    scaling.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_SCALING_CREATE_INFO_EXT;
    if (!configure_present_scaling(scaling)) return false;
    if (retained_resize_) {
      const auto capacity=reserved_extent(viewport);
      if (capacity.width<viewport.width || capacity.height<viewport.height)
        return fail("Native canvas exceeds the Vulkan image extent limit");
      extent={capacity.width,capacity.height};
    }
    VkSwapchainCreateInfoKHR info{};
    info.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface=native_surface_; info.minImageCount=std::max(3U,caps.minImageCount);
    if (caps.maxImageCount) info.minImageCount=std::min(info.minImageCount,caps.maxImageCount);
    info.imageFormat=format_; info.imageColorSpace=selected->colorSpace; info.imageExtent=extent;
    info.imageArrayLayers=1; info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if ((caps.supportedUsageFlags & info.imageUsage)!=info.imageUsage) return fail("Vulkan surface lacks required render/diagnostic usages");
    info.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE; info.preTransform=caps.currentTransform;
    info.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha&info.compositeAlpha)) info.compositeAlpha=static_cast<VkCompositeAlphaFlagBitsKHR>(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha+1));
    info.presentMode=present_mode_; info.clipped=VK_TRUE; info.oldSwapchain=swapchain_;
    if (retained_resize_) info.pNext=&scaling;
    VkSwapchainKHR next{};
    if (!check(vkCreateSwapchainKHR(device_,&info,nullptr,&next),"Create Vulkan swapchain")) return false;
    feedback_.invalidate(); if (swapchain_) vkDestroySwapchainKHR(device_,swapchain_,nullptr);
    swapchain_=next; generation_.size={extent.width,extent.height};
    presentation_extent_=viewport;
    if (!check(vkGetSwapchainImagesKHR(device_,swapchain_,&count,nullptr),"Query swapchain images")) return false;
    std::vector<VkImage> images(count);
    if (!check(vkGetSwapchainImagesKHR(device_,swapchain_,&count,images.data()),"Read swapchain images")) return false;
    surfaces_.reserve(images.size());
    rendered_.reserve(images.size());
    for (auto image:images) {
      GrVkImageInfo image_info; image_info.fImage=image; image_info.fFormat=format_;
      image_info.fImageUsageFlags=info.imageUsage; image_info.fLevelCount=1; image_info.fCurrentQueueFamily=family_;
      auto target=GrBackendRenderTargets::MakeVk(extent.width,extent.height,image_info);
      auto surface=hdr ? SkSurfaces::WrapBackendRenderTarget(context_.get(),target,kTopLeft_GrSurfaceOrigin,
                                                             kRGBA_F16_SkColorType,hdr_.surface_color_space(),nullptr)
                       : SkSurfaces::WrapBackendRenderTarget(context_.get(),target,kTopLeft_GrSurfaceOrigin,kBGRA_8888_SkColorType,nullptr,nullptr);
      if (!surface) return fail("Skia failed to wrap a Vulkan swapchain image");
      surfaces_.push_back(std::move(surface));
      VkSemaphore semaphore{};
      VkSemaphoreCreateInfo create{};
      create.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      if (!check(vkCreateSemaphore(device_,&create,nullptr,&semaphore),"Create presentation semaphore")) return false;
      rendered_.push_back(semaphore);
    }
    if (!allocate_working({extent.width,extent.height})) return false;
    ++metrics_.generation; ++metrics_.resize_commits; metrics_.active_generations=1;
    metrics_.peak_active_generations=1; metrics_.peak_total_generations=1;
    metrics_.swap_chain_buffer_count=count; suspended_=false;
    return true;
  }
  bool allocate_working(PhysicalSize size) {
    // Dynamic MSAA lets Ganesh tessellate paths too large for its coverage atlas
    // on the GPU instead of rasterizing a CPU mask and uploading it every frame.
    const SkSurfaceProps working_props(SkSurfaceProps::kDynamicMSAA_Flag,kUnknown_SkPixelGeometry);
    // Unbudgeted like its copies on write: the playback cache retains its snapshots under its own GPU
    // ledger, and counted in Ganesh's budget they would keep it full (no transient scratch reuse).
    working_=SkSurfaces::RenderTarget(context_.get(),skgpu::Budgeted::kNo,
      SkImageInfo::Make(size.width,size.height,kRGBA_F16_SkColorType,kPremul_SkAlphaType),
      0,kTopLeft_GrSurfaceOrigin,&working_props);
    if (!working_) return fail("Could not allocate the linear F16 Vulkan working surface");
    damage_planner_.reset(1);
    return true;
  }
  // A rotated view draws a larger unrotated working image. The first rotation
  // reserves the worst-case extent, so turning the view never reallocates; a
  // settled return to the plain view gives the memory back.
  bool fit_working_to_view(const WorkingCanvasView& view) {
    if (!working_) return true;
    const PhysicalSize base=generation_.size;
    const auto width=std::uint32_t(working_->width()), height=std::uint32_t(working_->height());
    if (view.oriented) {
      if (width>=view.pixel_width && height>=view.pixel_height) return true;
      const auto margin=core::worst_case_viewport_margin(presentation_extent_.width,presentation_extent_.height);
      const PhysicalSize wanted{std::max({base.width,view.pixel_width,presentation_extent_.width+2*margin.x}),
                                std::max({base.height,view.pixel_height,presentation_extent_.height+2*margin.y})};
      if (!drain()) return false;
      invalidate_color_samples(); return allocate_working(wanted);
    }
    if (!rotation_settled_ || (width<=base.width && height<=base.height)) return true;
    if (!drain()) return false;
    invalidate_color_samples(); return allocate_working(base);
  }
  WorkingCanvasView working_view() const {
    const auto rotation=composed_image_ ? core::CanvasViewRotation{} : rotation_;
    return working_canvas_view(rotation,camera_,logical_width_,logical_height_,device_scale_,
                               presentation_extent_.width,presentation_extent_.height);
  }
  bool render(bool redraw, bool retry = true) {
    if (!healthy() || suspended_ || !scene_ || !slot()) return false;
    // Diagnostic captures read this exact frame back, so they still wait.
    if (!playback_pacing_ && !gpu_frames_idle(frames_)) {
      if (!capture_) return defer_present(redraw, 1);
      if (!wait_frames("Frame slot wait")) return false;
    }
    // The playback fill renders on this context and queue, and its images are released only
    // once its GPU work has finished. A frame recorded before that allocates on top of them (a
    // Final fill of 9-11 GB under a frame of 6-11 GB at large zoom). The frame's own GPU work
    // queues behind the fill in any case: wait for it like for the previous frame, without blocking.
    if (!playback_pacing_ && !capture_ && fill_on_gpu()) return defer_present(redraw, 2);
    // A stand-in already shows this view: nothing to draw until the view moves again or rests.
    if (!redraw && stand_in_.pending() && !view_changed_ && view_moving()) return defer_present(false, 3);
    redraw = std::exchange(deferred_redraw_, false) || redraw;
    const double trace_begin = core::interaction_trace_now();
    present_pending_ = false;
    const RenderCacheScope caches(shared_->caches);
    begin_particle_presentation(metrics_.frames_presented,this,particle_viewport_);
    if (traced_) (void)traced_->prepare(*context_);
    const auto layers = traced_ ? traced_->provider() : Layer3DDrawProvider{};
    const auto identity = layer_3d_presentation_identity(&layers);
    if (identity != layer_identity_) {
      auto next=layer_3d_presentation_stamps(*scene_,&layers);
      if (const auto dirty=layer_3d_presentation_damage(*scene_,layer_stamps_,next)) damage_planner_.damage(*dirty);
      layer_stamps_=std::move(next);
      layer_identity_ = identity; redraw = true;
      invalidate_color_samples(true);
    }
    const auto view=working_view();
    if (!fit_working_to_view(view)) return false;
    // The unrotated working image: the viewport itself unless the view is rotated.
    const PhysicalSize extent{view.pixel_width,view.pixel_height};
    const auto screen_extent=presentation_extent_;
    static const auto enabled = [](const char* name) {
#if defined(_WIN32)
      char value[2]{};
      std::size_t size{};
      return getenv_s(&size, value, sizeof(value), name) == 0 && size == sizeof(value) && value[0] == '1';
#else
      const auto* value = std::getenv(name);
      return value && std::strcmp(value, "1") == 0;
#endif
    };
    static const bool stage_timings = enabled("VECTO_RENDER_STAGE_TIMINGS");
    static const bool line_timings = enabled("VECTO_MOTION_LINE_TIMINGS");
    static const bool cache_disabled = enabled("VECTO_DISABLE_MOTION_LINE_CACHE");
    metrics_.last_render_stages = {};
    metrics_.last_renderer_duration_ms = 0.0;
    auto& stages = metrics_.last_render_stages;
    stages.enabled = stage_timings;
    stages.motion_line_attribution_enabled = stage_timings && line_timings;
    // Acquire before recording effects: a hidden/busy swapchain must not retain
    // another unsubmitted denoise graph on every incoming scrub update.
    const std::uint64_t pacing_timeout = (playback_pacing_ || capture_) && !retrying_ ? gpu_timeout_ns : 0;
    auto& frame=frames_[frame_];
    if (frame.pending) {
      const auto waited=vkWaitForFences(device_,1,&frame.fence,VK_TRUE,pacing_timeout);
      if (waited==VK_TIMEOUT) return defer_present(redraw, 4);
      if (!check(waited,"Frame slot wait")) return false;
      frame.pending=false;
    }
    const auto presented = wait_present(frame_, pacing_timeout);
    if (presented == VK_TIMEOUT) return defer_present(redraw, 5);
    if (!check(presented, "Presentation slot wait")) return false;
    // Ganesh frees a finished frame's temporary images only when it next submits, which is
    // after the following frame has allocated its own. Free them before drawing instead: a
    // zoom drag over large effect stacks otherwise holds several frames of them at once.
    context_->checkAsyncWorkCompletion();
    std::uint32_t index{};
    VkResult acquire;
    {
      RenderStageTimer timer(nullptr, stage_timings ? &stages.acquire_image : nullptr);
      const auto acquire_timeout=std::max(pacing_timeout,minimum_acquire_timeout_);
      acquire=vkAcquireNextImageKHR(device_,swapchain_,acquire_timeout,frame.acquired,VK_NULL_HANDLE,&index);
    }
    if (acquire==VK_NOT_READY || acquire==VK_TIMEOUT) return defer_present(redraw, 6);
    if (acquire==VK_ERROR_OUT_OF_DATE_KHR) {
      if (!retry) return fail("Vulkan surface remained out of date after resize");
      // The Qt resize notification can arrive after the native surface changes.
      auto size=presentation_extent_; generation_.size={};
      if (!resize(size)) return false;
      return render(true,false);
    }
    if (acquire!=VK_SUBOPTIMAL_KHR && !check(acquire,"Acquire Vulkan image")) return false;
    // A transient resize image must not enter the exact-size playback cache.
    const auto playback_view = (interactive_resize_ || !particle_viewport_.exact()) ? std::string{} : playback_cache_.view(view.camera, view.logical_width, view.logical_height, device_scale_, overlay_ ? &*overlay_ : nullptr, &layers);
    auto playback_image = redraw && !interactive_resize_ && particle_viewport_.exact() ? playback_cache_.frame(*scene_, playback_view, context_.get(),
        {view.camera, view.logical_width, view.logical_height, device_scale_, extent.width, extent.height, overlay_ ? &*overlay_ : nullptr, &layers}) : sk_sp<SkImage>{};
    // A live Full Frames frame with a repeatable 3D Layer body (the Filament viewport layer) is never
    // retained: it may show the previous pose's body or an unsettled one. The lookup above keeps the
    // stable key, so the frames the cache fill drew with settled bodies are presented.
    const bool live_layer_bodies = layers.repeatable && scene_->layers_3d && !scene_->layers_3d->layers.empty() &&
        !core::playback_output_view(playback_view) &&
        core::PlaybackCache::instance().preferences().mode == core::PlaybackCacheMode::full_frames;
    const std::string live_playback_view = live_layer_bodies ? std::string{} : playback_view;
    // Partial redraw plan for the persistent working surface. Positional playback
    // effect addresses need every effect drawn, so cacheable frames draw fully.
    const auto* overlay = overlay_ ? &*overlay_ : nullptr;
    const bool cacheable_frame =
        core::PlaybackCache::instance().valid(scene_->playback) && !live_playback_view.empty();
    const bool retained_reset = view_changed_ || retained_reset_ || planned_extent_ != extent ||
        application::HistogramService::instance().needs_render(scene_->playback.session_id);
    // Tiles must also follow scenes that are presented without drawing them.
    // Playback changes every frame, and histogram renders draw every item once.
    if (redraw) { artwork_tiles_.observe(*scene_, &layers); scope_identities_.observe(*scene_, &layers); }
    const bool tiles_allowed = !interactive_resize_ && !playback_pacing_ &&
        !application::HistogramService::instance().needs_render(scene_->playback.session_id);
    SceneDamage damage;
    if (redraw && !playback_image) {
      damage = damage_planner_.plan(0, *scene_, overlay,
          {view.camera, view.logical_width, view.logical_height, device_scale_}, retained_reset);
      // A cacheable frame is never drawn in part. A working surface that already shows
      // the scene needs no draw at all: a selection or other overlay change presents it.
      if (cacheable_frame && !damage.skip) {
        damage = SceneDamage{};
        damage.resets_peers = true;
      }
    }
    const NavigationStandIn::View shown_view{view.camera, view.logical_width, view.logical_height, device_scale_,
                                             extent.width, extent.height};
    const auto sharp_frame_shown = [&] {
      stand_in_.clear();
      navigation_submit_ = false;
      sharp_preview_.reset();
      if (!view.oriented && preview_source_) sharp_preview_ = SharpPreview{preview_source_->uniqueID(), shown_view};
    };
    // A scene that draws the picture of the sampled one (an edit to objects nothing reads) is
    // the same content: the base level and a stand-in being filled in stay valid.
    const bool same_picture = sampled_scene_identity_ &&
        scene_picture_unchanged(*scene_, sampled_scene_generation_);
    if (playback_image) {
      preview_source_ = std::move(playback_image); invalidate_color_samples(true);
      if (!navigation_submit_ && sampled_scene_generation_ != scene_->generation && !same_picture) {
        stand_in_.base().content_changed();
      }
      sharp_frame_shown();
      presented_replays_ = datamosh_replays(*scene_);
      sampled_scene_generation_ = scene_->generation; sampled_scene_identity_ = scene_->paint_identity; view_changed_ = false;
      damage_planner_.invalidate();  // the working surface no longer matches the shown frame
    } else if (redraw && damage.skip && preview_source_) {
      // The working surface already shows this scene; only the overlay changed. A newer scene
      // with the same picture (empty damage) is recorded, so the next change continues from it.
      ++metrics_.presentation_only_frames;
      damage_planner_.drawn(0, *scene_, overlay, damage);
      sampled_scene_generation_ = scene_->generation;
      sampled_scene_identity_ = scene_->paint_identity;
    } else if (redraw) {
      PlaybackRenderScope playback_scope(playback_cache_, scene_->playback, live_playback_view);
      RenderStageTimer timer(stage_timings ? &stages.prepare_ms : nullptr);
      // A pan or zoom of the document the last sharp picture shows. A zoom re-evaluates the scene
      // for its scale, so the canvas says which submits are navigation. Edits, playback, captures,
      // resizes and views with 3D bodies or a turned canvas render their whole frame as before.
      const bool navigation = std::exchange(navigation_submit_, false);
      const bool same_scene = same_picture || (sampled_scene_generation_==scene_->generation &&
          sampled_scene_identity_==scene_->paint_identity);
      const bool content_changed = !navigation && !same_scene;
      if (content_changed) stand_in_.base().content_changed();
      const bool sharp_kept = preview_source_ && sharp_preview_ &&
          sharp_preview_->image == preview_source_->uniqueID();
      const bool paced = (stand_in_.pending() ? same_scene || navigation : navigation && view_changed_ && sharp_kept) &&
          tiles_allowed && !view.oriented && !capture_ && !traced_ && particle_viewport_.exact() &&
          !(scene_->layers_3d && !scene_->layers_3d->layers.empty());
      if (!paced) stand_in_.clear();
      // Held through the draw: a pass that leaves rasters out shows this picture instead.
      const auto sharp_picture = paced && !stand_in_.pending() ? preview_source_ : sk_sp<SkImage>{};
      if (paced) {
        if (!budget_view_ || !budget_view_->same_as(shown_view)) navigation_budget_.begin_sequence();
        budget_view_ = shown_view;
        navigation_budget_.begin_pass(!view_moving());
        invalidate_color_samples(true);
      }
      const bool budgeted = paced && !navigation_budget_.stuck();
      const EffectRenderBudgetScope render_budget(budgeted ? &navigation_budget_ : nullptr);
      if (view_changed_ || sampled_scene_generation_!=scene_->generation || sampled_scene_identity_!=scene_->paint_identity) {
        invalidate_color_samples(true); sampled_scene_generation_=scene_->generation;
        sampled_scene_identity_=scene_->paint_identity;
      }
      // A Datamosh catch-up (pause after cached playback, scrub, seek) must not
      // present its intermediate states. While the image on screen shows the same
      // simulated content and view, keep it until the replay converges; edits make
      // new replays and still show progress live, so manipulation is never frozen.
      auto held=!view_changed_ && preview_source_ && same_datamosh_replays(presented_replays_,*scene_) &&
          datamosh_catch_up_pending(*scene_,*working_->getCanvas()) ? preview_source_ : sk_sp<SkImage>{};
      view_changed_=false;
      // submit owns this snapshot; normalize its redraw metadata in place rather
      // than copying tens of thousands of instance records a second time.
      // Release the previous snapshot first: if nothing else (e.g. the playback
      // cache) retains it, drawing no longer forces a whole-surface copy-on-write.
      // A refinement keeps the shown picture until its frame completes: abandoned, it stays on screen.
      const bool refinement = refinement_generation_ == scene_->generation && !capture_ && !playback_pacing_;
      auto shown_picture = refinement ? preview_source_ : sk_sp<SkImage>{};
      std::optional<RefinementYieldScope> refinement_scope;
      if (refinement) refinement_scope.emplace(context_.get());
      preview_source_.reset();
      auto* working_canvas=working_->getCanvas();
      SkAutoCanvasRestore restore(working_canvas,true);
      working_canvas->clipRect(SkRect::MakeWH(static_cast<float>(extent.width),static_cast<float>(extent.height)));
      const ProgressiveDrawScope progressive;
      SceneDamage drawn_damage = damage;
      if (drawn_damage.skip) drawn_damage = SceneDamage{};  // no snapshot to reuse
      const SceneDrawOverrides overrides{.damage = &drawn_damage, .scopes = &scope_identities_, .layers_3d = &layers};
      const auto tiled = tiles_allowed ? artwork_tiles_.draw(*working_canvas, *scene_,
          {view.camera, view.logical_width, view.logical_height, device_scale_, extent.width, extent.height, 0},
          overlay, drawn_damage, &text_cache_, &appearance_cache_, &scope_identities_, &layers) : std::nullopt;
      const auto m = tiled ? *tiled : draw_evaluated_scene(*working_canvas,*scene_,extent.width,extent.height,
        view.camera,view.logical_width,view.logical_height,device_scale_,&text_cache_,&appearance_cache_,overlay,false,
        nullptr,&overrides);
      metrics_.artwork_tile_renders=artwork_tiles_.renders(); metrics_.artwork_tile_reuses=artwork_tiles_.reuses();
      metrics_.artwork_tile_bytes=artwork_tiles_.bytes();
      damage_planner_.drawn(0,*scene_,overlay,drawn_damage); planned_extent_=extent;
      retained_reset_=m.paint_refine_pending || m.provisional_effect_stages;
      if (!drawn_damage.full_redraw) ++metrics_.partial_redraw_frames;
      metrics_.scene_items_visited+=m.items_visited; metrics_.scene_draw_calls+=m.draw_calls;
      metrics_.last_renderer_duration_ms=m.duration_ms;
      metrics_.image_uploads+=m.image_uploads;
      metrics_.paint_refine_pending=m.paint_refine_pending;
      metrics_.image_upload_bytes+=m.image_upload_bytes;
      metrics_.image_cache_hits+=m.image_cache_hits;
      metrics_.instance_records+=m.instance_records;
      metrics_.instance_batches+=m.instance_batches;
      metrics_.text_raster_cache_hits+=m.text_raster_cache_hits;
      metrics_.text_raster_cache_misses+=m.text_raster_cache_misses;
      metrics_.text_raster_cache_evictions+=m.text_raster_cache_evictions;
      metrics_.effect_cache_hits+=m.effect_cache_hits;
      metrics_.effect_cache_misses+=m.effect_cache_misses;
      metrics_.effect_cache_evictions+=m.effect_cache_evictions;
      metrics_.effect_surface_allocations+=m.effect_surface_allocations;
      metrics_.effect_surface_failures+=m.effect_surface_failures;
      metrics_.camera_lens_layers=m.camera_lens_layers; metrics_.camera_lens_fallbacks=m.camera_lens_fallbacks;
      metrics_.material_sampled_pixels+=m.material_sampled_pixels;
      metrics_.skia_path_resources_created+=m.path_resources_created;
      metrics_.skia_path_resources_updated+=m.path_resources_updated;
      metrics_.material_cache_misses+=m.material_tile_cache_misses;
      metrics_.interactive_readbacks+=m.gpu_readbacks;
      metrics_.text_raster_cache_bytes=m.text_raster_cache_bytes;
      metrics_.effect_cache_bytes=m.effect_cache_bytes;
      metrics_.material_cache_bytes=m.material_tile_cache_bytes;
      metrics_.retained_cache_bytes=appearance_cache_.bytes();
      trace_scene_draw(m, budgeted, budgeted ? navigation_budget_.deferred() : 0, bool(tiled), drawn_damage.full_redraw);
      if (refinement_scope && refinement_scope->abandoned()) {
        // Input arrived during the Final refinement: the working image is incomplete. Keep the
        // picture on screen, redraw the whole surface next time and let the canvas ask again.
        preview_source_ = std::move(shown_picture);
        damage_planner_.invalidate();
        retained_reset_ = true;
        sampled_scene_generation_ = 0;
        core::interaction_trace("REFINEMENT_ABANDONED", "generation=%llu",
            static_cast<unsigned long long>(scene_->generation));
        if (refinement_abandoned_) refinement_abandoned_();
      } else if (budgeted && navigation_budget_.deferred()) {
        // Rasters are still missing: the working image is not a picture of the scene. Show the
        // last sharp one at this view and render the next rasters with the next frame.
        if (!stand_in_.pending()) stand_in_.keep(sharp_picture, sharp_preview_->view);
        stand_in_.draw(*working_canvas, *scene_, overlay, shown_view);
        damage_planner_.invalidate();
        retained_reset_ = true;
        sharp_preview_.reset();
        preview_source_=working_->makeImageSnapshot(); presented_replays_=datamosh_replays(*scene_);
      } else if (held && m.provisional_effect_stages) preview_source_=std::move(held);
      else {
        preview_source_=working_->makeImageSnapshot(); presented_replays_=datamosh_replays(*scene_);
        sharp_frame_shown();
      }
      playback_scope.finish(preview_source_, !m.effect_surface_failures && !m.provisional_effect_stages,
          nullptr, !m.effect_surface_failures && m.provisional_effect_stages);
    }
    poll_particle_counts(*scene_,metrics_,&layers);
    if (!preview_source_) return fail("Working image snapshot failed");
    // Ganesh's fragment/transfer wait mask does not cover its first layout transition.
    // Consume acquire exactly once, GPU-side, before any subsequent work on this queue.
    const VkPipelineStageFlags acquired_stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo acquired_wait{};
    acquired_wait.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    acquired_wait.waitSemaphoreCount=1; acquired_wait.pWaitSemaphores=&frame.acquired;
    acquired_wait.pWaitDstStageMask=&acquired_stage;
    if (!check(vkQueueSubmit(queue_,1,&acquired_wait,VK_NULL_HANDLE),"Queue acquired image wait")) return false;
    auto& surface=surfaces_[index]; auto* canvas=surface->getCanvas();
    if (!material_pipelines_warmed_) { detail::warm_material_pipelines(*canvas); material_pipelines_warmed_=true; }
    // Initialize the reserve band too; it must never contain pixels inherited
    // from another drawable while the native window exposes a larger viewport.
    canvas->clear(SkColorSetRGB(13,13,13));
    SkAutoCanvasRestore viewport_clip(canvas,true);
    canvas->clipRect(SkRect::MakeWH(static_cast<float>(screen_extent.width),static_cast<float>(screen_extent.height)));
    {
      RenderStageTimer timer(stage_timings ? &stages.display_ms : nullptr);
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setDither(true);
      const SkMatrix working_to_screen=detail::sk_matrix(view.working_to_screen);
      // A rotated view is the only resampling step: the working image turns
      // bilinearly onto the screen. The plain view stays an exact 1:1 copy.
      auto source=view.oriented
          ? preview_source_->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
                SkSamplingOptions(SkFilterMode::kLinear),&working_to_screen)
          : preview_source_->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
                SkSamplingOptions(SkFilterMode::kNearest));
      if (proof_transform_) source=proof_transform_->shader(std::move(source));
      // HDR replaces the monitor transform: the compositor owns display calibration.
      paint.setShader(hdr_.active() ? hdr_.shader(std::move(source),exposure_stops_)
                      : monitor_transform_ ? monitor_transform_->shader(std::move(source),exposure_stops_)
                                           : display_processor_->shader(std::move(source),exposure_stops_));
      canvas->drawPaint(paint);
      // Chrome and overlay draw in the unrotated working view and turn with it.
      if (view.oriented) canvas->concat(working_to_screen);
      if (!composed_image_) draw_display_chrome(*canvas,view);
    }
    metrics_.last_overlay_duration_ms = 0.0;
    metrics_.overlay_refine_pending = false;
    if (overlay_) {
      const auto start=std::chrono::steady_clock::now();
      draw_canvas_overlay(*canvas,*overlay_,*scene_,extent.width,extent.height,
        view.camera,view.logical_width,view.logical_height,device_scale_,stage_timings ? &stages : nullptr,
        cache_disabled ? nullptr : &motion_cache_,&metrics_.overlay_refine_pending);
      metrics_.last_overlay_duration_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    }
    if (capture_) {
      DiagnosticGpuFrame captured; captured.width=extent.width; captured.height=extent.height;
      captured.bgra_pixels.resize(std::size_t(captured.width)*captured.height*4);
      if (surface->readPixels(SkImageInfo::Make(captured.width,captured.height,kBGRA_8888_SkColorType,kPremul_SkAlphaType),
          captured.bgra_pixels.data(),std::size_t(captured.width)*4,0,0)) {
        captured.hash=1469598103934665603ULL;
        for (auto byte:captured.bgra_pixels) { captured.hash^=byte; captured.hash*=1099511628211ULL; }
        diagnostic_=std::move(captured);
      } else return fail("Explicit Vulkan diagnostic readback failed");
    }
    auto signal=GrBackendSemaphores::MakeVk(rendered_[index]);
    GrFlushInfo flush; flush.fNumSemaphores=1; flush.fSignalSemaphores=&signal;
    trace_frame(flush, trace_begin, redraw, int(scene_->quality));
    bool submitted = false;
    {
      RenderStageTimer timer(stage_timings ? &stages.flush_ms : nullptr,
          stage_timings ? &stages.flush_submit : nullptr);
      {
        RenderStageTimer split(nullptr,stage_timings ? &stages.flush_commands : nullptr);
        submitted = context_->flush(surface.get(),SkSurfaces::BackendSurfaceAccess::kPresent,flush)==GrSemaphoresSubmitted::kYes;
      }
      if (submitted) {
        RenderStageTimer split(nullptr,stage_timings ? &stages.submit_commands : nullptr);
        submitted = context_->submit(GrSyncCpu::kNo);
      }
    }
    if (!submitted) {
      // The recovery destroys the swapchain surface whose canvas this clip scope restores.
      viewport_clip.restore();
      return recover_presentation(retry);
    }
    ++metrics_.gpu_submissions;
    if (traced_) traced_->finish();
    if (swapchain_maintenance_ &&
        !check(vkResetFences(device_, 1, &present_fences_[frame_]), "Reset presentation fence")) return false;
    VkSwapchainPresentFenceInfoEXT completion{};
    completion.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
    completion.swapchainCount = 1;
    completion.pFences = &present_fences_[frame_];
    VkPresentInfoKHR present{};
    present.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.pNext = swapchain_maintenance_ ? &completion : nullptr;
    present.waitSemaphoreCount=1; present.pWaitSemaphores=&rendered_[index];
    present.swapchainCount=1; present.pSwapchains=&swapchain_; present.pImageIndices=&index;
    ++metrics_.present_attempts;
    VkResult result;
    {
      RenderStageTimer timer(stage_timings ? &stages.present_ms : nullptr,
          stage_timings ? &stages.queue_present : nullptr);
      // The observer can throw after vkQueuePresentKHR has enqueued its work.
      presentation_fence_pending_[frame_] = swapchain_maintenance_;
      result=feedback_.submit(device_,queue_,swapchain_,present,shared_->present_wait);
      if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
          result == VK_ERROR_FEATURE_NOT_PRESENT || result == VK_ERROR_EXTENSION_NOT_PRESENT) {
        presentation_fence_pending_[frame_] = false;
      }
    }
    if (result!=VK_SUBOPTIMAL_KHR && result!=VK_ERROR_OUT_OF_DATE_KHR && !check(result,"Present Vulkan image")) return false;
    {
      RenderStageTimer timer(nullptr, stage_timings ? &stages.signal_frame_fence : nullptr);
      if (!check(vkResetFences(device_,1,&frame.fence),"Reset frame fence")) return false;
      VkSubmitInfo submit{};
      submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
      if (!check(vkQueueSubmit(queue_,1,&submit,frame.fence),"Signal frame fence")) return false;
    }
    frame.pending=true; frame_=(frame_+1)%frames_.size();
    ++metrics_.fence_signals; ++metrics_.frames_presented;
    if (!redraw) ++metrics_.presentation_only_frames;
    poll_working_samples();
    // Rasters of the moved view are still missing: the next pass follows this frame.
    if (stand_in_.pending()) (void)defer_present(true);
    return true;
  }
  // Rebuilds the swapchain when the wanted output encoding changed, otherwise
  // re-presents with the current mapping.
  bool refresh_output_mode() {
    if (!swapchain_ || suspended_ || !healthy()) return true;
    if (hdr_.needs_swapchain()) {
      const auto size=presentation_extent_; generation_.size={};
      if (!resize(size)) return false;
      return !scene_ || render(true);
    }
    return !scene_ || render(false);
  }
  void draw_display_chrome(SkCanvas& canvas, const WorkingCanvasView& view) {
    ::vecto::renderer::draw_display_chrome(canvas, *scene_, view.camera, overlay_ ? &*overlay_ : nullptr,
        view.logical_width, view.logical_height, device_scale_, {view.pixel_width, view.pixel_height});
  }
  using SampleRequest = vecto::application::ColorSampleRequest;
  ::vecto::renderer::detail::ColorSampler sampler_;
  std::uint64_t sampled_scene_generation_{~std::uint64_t{0}};
  std::shared_ptr<const std::uint8_t> sampled_scene_identity_;
  std::uint32_t sampled_width_{}, sampled_height_{};
  void invalidate_color_samples(bool preserve_snapshot = false) { sampler_.invalidate(preserve_snapshot); }
  bool begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects) {
    if (!healthy() || suspended_) return false;
    const auto view=working_view();
    const auto image = !effects.empty() && scene_ && working_ ? effect_input_snapshot(*working_,preview_source_,
        *scene_,effects,view.camera,view.logical_width,view.logical_height,device_scale_,overlay_ ? &*overlay_ : nullptr) : preview_source_;
    return sampler_.begin_snapshot(image);
  }
  void end_color_sample_snapshot() { sampler_.end_snapshot(); }
  SampleRequest request_working_samples(const std::vector<vecto::application::ColorSamplePoint>& points) {
    // Interactive resizes keep surface capacity, so the visible extent bounds samples.
    const auto view=working_view();
    if (!view.oriented) return sampler_.request(context_.get(), preview_source_, healthy() && !suspended_,
        presentation_extent_, points, metrics_, [] { return true; });
    // Screen pixels of a rotated view sample the unrotated working pixel under them.
    SkMatrix to_working;
    if (!detail::sk_matrix(view.working_to_screen).invert(&to_working)) to_working.reset();
    std::vector<vecto::application::ColorSamplePoint> working_points;
    working_points.reserve(points.size());
    for (const auto point : points) {
      const auto mapped=to_working.mapPoint({point.x+0.5F,point.y+0.5F});
      working_points.push_back({int(std::floor(mapped.x())),int(std::floor(mapped.y()))});
    }
    return sampler_.request(context_.get(), preview_source_, healthy() && !suspended_,
        {view.pixel_width,view.pixel_height}, working_points, metrics_, [] { return true; });
  }
  void poll_working_samples() { sampler_.poll(context_.get(), healthy() && !suspended_, metrics_); }
  std::uint64_t working_color_revision() const { return sampler_.revision(); }
  void document_changed() {  // another project: reuse nothing kept for its document
    if (!drain()) return;  // shared caches can own Vulkan objects of frames in flight
    playback_cache_.reset(); preview_source_.reset(); stand_in_.reset(); invalidate_color_samples(); damage_planner_.invalidate(); artwork_tiles_.clear(); scope_identities_.clear(); text_cache_.clear(); appearance_cache_.clear();
    if (shared_) { const RenderCacheScope caches(shared_->caches); forget_particle_presentation(this); shared_->caches.clear(); shared_->context->purgeUnlockedResources(GrPurgeResourceOptions::kAllResources); }
  }
  PresenterMetrics shutdown() noexcept {
    if (quarantined_) return metrics_;
    retire_presentations();
    invalidate_color_samples();
    if (device_ && !drain()) {
      quarantined_=true; terminal_latch.store(true); ++metrics_.process_lifetime_quarantines;
      metrics_.process_gpu_terminal=true; return metrics_;
    }
    playback_cache_.reset();
    sampler_.clear(); preview_source_.reset(); stand_in_.reset(); working_.reset(); artwork_tiles_.clear(); scope_identities_.clear(); surfaces_.clear();
    text_cache_.clear(); appearance_cache_.clear();
    if (device_) {
      for (auto semaphore:rendered_) vkDestroySemaphore(device_,semaphore,nullptr);
      rendered_.clear();
      for (auto& fence : present_fences_) {
        if (fence) vkDestroyFence(device_, fence, nullptr);
        fence = VK_NULL_HANDLE;
      }
      feedback_.invalidate(); if (swapchain_) vkDestroySwapchainKHR(device_,swapchain_,nullptr);
      for (auto& frame:frames_) {
        if (frame.acquired) vkDestroySemaphore(device_,frame.acquired,nullptr);
        if (frame.fence) vkDestroyFence(device_,frame.fence,nullptr);
        frame={};
      }
    }
    hdr_.detach(); heartbeat_.reset();
    if (native_surface_) vkDestroySurfaceKHR(instance_,native_surface_,nullptr);
    // The Vulkan WSI driver may register Xlib extension-close callbacks. Keep
    // its instance (and loaded driver code) alive until XCloseDisplay runs them.
#if !defined(_WIN32)
    if (display_) XCloseDisplay(display_);
#endif
    if(shared_) { const RenderCacheScope caches(shared_->caches);forget_particle_presentation(this);forget_particle_presentation(&playback_cache_); }
    context_.reset(); shared_.reset();
    device_=VK_NULL_HANDLE; instance_=VK_NULL_HANDLE; native_surface_=VK_NULL_HANDLE;
    swapchain_=VK_NULL_HANDLE; physical_=VK_NULL_HANDLE; frame_=0;
    queue_=VK_NULL_HANDLE; display_=nullptr; metrics_.active_generations=0;
    return metrics_;
  }
};
LinuxCompositionPresenter::LinuxCompositionPresenter():impl_(std::make_unique<Impl>()) {}
std::string LinuxCompositionPresenter::playback_view(core::CanvasCamera camera, double width, double height,
    double scale, const CanvasOverlay* overlay) const {
  const auto layers=impl_->traced_ ? impl_->traced_->provider() : Layer3DDrawProvider{};
  return impl_->particle_viewport_.exact()?impl_->playback_cache_.view(camera, width, height, scale, overlay,&layers):std::string{};
}
void LinuxCompositionPresenter::set_playback_output_target(std::optional<PlaybackOutputTarget> target) {
  impl_->playback_cache_.set_output_target(std::move(target));
}
bool LinuxCompositionPresenter::service_playback_cache(PlaybackLayerBodies* bodies) {
  if (!impl_->healthy() || !impl_->working_ || !impl_->scene_ || impl_->interactive_resize_ || !impl_->particle_viewport_.exact()) return false;
  const RenderCacheScope caches(impl_->shared_->caches);
  const auto layers=impl_->traced_ ? impl_->traced_->provider() : Layer3DDrawProvider{};
  const ParticlePresentationScope background(impl_->metrics_.frames_presented,&impl_->playback_cache_);
  // The last canvas frame's images are released only once it has finished on the GPU: a fill
  // frame recorded before that would allocate on top of them.
  const bool frame_on_gpu = !impl_->playback_pacing_ &&
      !(impl_->poll_frames() && gpu_frames_idle(impl_->frames_));
  // A canvas frame that waits for the running fill unit goes first. Starting the next unit
  // made it wait again and again, for the two seconds fill_on_gpu() allows.
  impl_->playback_cache_.hold_renders(frame_on_gpu || impl_->present_pending_);
  // The document picture a stand-in shows around the last sharp one, before the cache fill.
  if (!frame_on_gpu && !impl_->present_pending_ && !impl_->playback_pacing_ && !impl_->stand_in_.pending() &&
      impl_->stand_in_.base().service(*impl_->context_, *impl_->working_, *impl_->scene_,
          impl_->overlay_ ? &*impl_->overlay_ : nullptr)) return true;
  const auto view=impl_->working_view();
  impl_->playback_cache_.idle(impl_->context_.get(), *impl_->working_, *impl_->scene_, view.camera,
      view.logical_width, view.logical_height, impl_->device_scale_, impl_->overlay_ ? &*impl_->overlay_ : nullptr,&layers,
      bodies);
  return impl_->playback_cache_.backlog();
}
void LinuxCompositionPresenter::release_finished_gpu_work() {
  if (!impl_->healthy() || !impl_->shared_) return;
  const RenderCacheScope caches(impl_->shared_->caches);
  impl_->context_->checkAsyncWorkCompletion();
}
LinuxCompositionPresenter::~LinuxCompositionPresenter() {
  if (impl_) { (void)impl_->shutdown(); if (impl_->quarantined_) (void)impl_.release(); }
}
bool LinuxCompositionPresenter::initialize(const LinuxNativeCanvas& handle,PhysicalSize size,std::uint64_t epoch) {
  if (impl_->shared_ || impl_->display_) {
    (void)impl_->shutdown();
    if (impl_->quarantined_) return false;
  }
  return impl_->initialize(handle,size,epoch);
}
bool LinuxCompositionPresenter::preview_resize(PhysicalSize size) {
  if (!impl_->healthy()) return false;
  if (size.empty()) suspend_zero_extent();
  // Retain the last presented frame until the canvas's resize timer commits
  // the latest extent. Rebuilding here drains the GPU, reallocates the Vulkan
  // swapchain/working surface and redraws the scene for every Qt resize event,
  // bypassing that coalescing during both panel and top-level window drags.
  return true;
}
bool LinuxCompositionPresenter::commit_resize(PhysicalSize size, bool interactive) {
  // The canvas submits the updated camera, projection and overlays immediately
  // after committing the extent. Drawing here presents the old view and forces
  // that submission to wait for an otherwise redundant GPU frame.
  return interactive ? impl_->resize_interactive(size) : impl_->resize(size);
}
bool LinuxCompositionPresenter::wait_for_present_slot() { return impl_->slot(); }
void LinuxCompositionPresenter::set_present_deferred_callback(std::function<void()> callback) {
  impl_->present_deferred_=std::move(callback);
}
bool LinuxCompositionPresenter::presentation_pending() const noexcept { return impl_->present_pending_; }
bool LinuxCompositionPresenter::retry_pending_presentation() {
  auto& impl=*impl_;
  if (!impl.present_pending_) return true;
  if (!impl.swapchain_ || impl.suspended_ || !impl.scene_) { impl.present_pending_=false; return true; }
  impl.retrying_=true;
  const bool presented=impl.render(false);
  impl.retrying_=false;
  return presented;
}
void LinuxCompositionPresenter::set_playback_pacing(bool playback) noexcept { if (playback && !impl_->playback_pacing_) prepare_playback_uploads(); impl_->playback_pacing_=playback; impl_->playback_cache_.set_playing(playback); if (impl_->heartbeat_) impl_->heartbeat_->set_running(playback); }
void LinuxCompositionPresenter::set_particle_viewport(ParticleViewport value) noexcept {
  if (impl_->particle_viewport_ == value) return;
  impl_->particle_viewport_ = value;
  // Only 3D particle bodies draw by this setting (every gesture toggles `editing`): a scene
  // without 3D Layers keeps its retained picture.
  if (!impl_->scene_ || impl_->scene_->layers_3d) {
    impl_->view_changed_ = true;
    impl_->retained_reset_ = true;
  }
}
void LinuxCompositionPresenter::store_pipeline_cache() { if (impl_->shared_) impl_->shared_->store_pipeline_cache(); }
void LinuxCompositionPresenter::document_changed() { impl_->document_changed(); }
bool LinuxCompositionPresenter::submit(const core::EvaluatedScene& scene,core::CanvasCamera camera,
    double width,double height,double scale,std::optional<CanvasOverlay> overlay) {
  impl_->composed_image_=false;
  // A deferred present keeps its view change until the frame is drawn.
  impl_->view_changed_=impl_->view_changed_ || impl_->camera_.pan!=camera.pan || impl_->camera_.zoom!=camera.zoom ||
    impl_->logical_width_!=width || impl_->logical_height_!=height || impl_->device_scale_!=scale;
  // Paint Layer tiles still converting to the zoom's level need another redraw.
  const bool presentation_only = impl_->preview_source_ && impl_->source_scene_ == &scene &&
    !impl_->view_changed_ && !impl_->metrics_.paint_refine_pending && impl_->sampled_scene_generation_ == scene.generation &&
    presentation_only_scene_reusable(scene, impl_->sampled_scene_identity_, impl_->overlay_, overlay);
  if (!presentation_only) {
    auto& cache = core::PlaybackCache::instance();
    impl_->scene_lease_ = cache.find(scene.playback.key(core::PlaybackCacheKind::scene,
        scene.playback_image ? scene.playback_view : ""), scene.playback, false);
    if (impl_->scene_lease_) {
      impl_->scene_ = &std::static_pointer_cast<const core::PlaybackScene>(impl_->scene_lease_->payload)->scene;
      impl_->owned_scene_.reset();
    } else {
      impl_->owned_scene_ = scene; impl_->scene_ = &*impl_->owned_scene_;
    }
  }
  impl_->source_scene_=&scene;
  if (std::exchange(impl_->refinement_next_, false)) impl_->refinement_generation_ = scene.generation;
  impl_->camera_=camera; impl_->logical_width_=width; impl_->logical_height_=height;
  impl_->device_scale_=scale; impl_->overlay_=std::move(overlay);
  // Qt publishes its initial scene before the native canvas exists.
  return !impl_->swapchain_ || impl_->suspended_ || impl_->render(!presentation_only);
}
void LinuxCompositionPresenter::note_refinement() noexcept { impl_->refinement_next_ = true; }
void LinuxCompositionPresenter::set_refinement_abandoned_callback(std::function<void()> callback) {
  impl_->refinement_abandoned_ = std::move(callback);
}
void LinuxCompositionPresenter::note_navigation() noexcept {
  impl_->navigation_submit_ = true;
  impl_->last_navigation_ = std::chrono::steady_clock::now();
}
void LinuxCompositionPresenter::set_view_rotation(core::CanvasViewRotation rotation, bool settled) noexcept {
  rotation.degrees=core::normalized_view_degrees(rotation.degrees);
  if (impl_->rotation_!=rotation) impl_->view_changed_=true;
  impl_->rotation_=rotation;
  impl_->rotation_settled_=settled;
}
bool LinuxCompositionPresenter::submit_composed_image(sk_sp<SkImage> image) {
  auto& impl=*impl_;
  if (!image || !impl.swapchain_ || impl.suspended_ || !image->isTextureBacked() ||
      image->width()!=int(impl.presentation_extent_.width) || image->height()!=int(impl.presentation_extent_.height)) {
    std::fprintf(stderr,"Composed image rejected: image=%dx%d canvas=%ux%u texture=%d swapchain=%d suspended=%d\n",image ? image->width():0,image ? image->height():0,impl.presentation_extent_.width,impl.presentation_extent_.height,image && image->isTextureBacked(),bool(impl.swapchain_),impl.suspended_);
    return false;
  }
  impl.owned_scene_.emplace(); impl.scene_=&*impl.owned_scene_; impl.source_scene_=nullptr;
  impl.scene_lease_.reset(); impl.overlay_.reset(); impl.traced_.reset();
  impl.preview_source_=std::move(image); impl.deferred_redraw_=false; impl.composed_image_=true;
  impl.logical_width_=impl.presentation_extent_.width; impl.logical_height_=impl.presentation_extent_.height; impl.device_scale_=1.;
  impl.damage_planner_.invalidate(); impl.invalidate_color_samples(true);
  return impl.render(false);
}
void LinuxCompositionPresenter::set_traced_layer(std::shared_ptr<TracedLayer> layer) noexcept {
  impl_->traced_=std::move(layer);
}
bool LinuxCompositionPresenter::set_exposure(float stops) {
  if (!std::isfinite(stops) || stops < -20 || stops > 20) return false;
  if (impl_->exposure_stops_==stops) return true;
  impl_->exposure_stops_=stops;
  return !impl_->swapchain_ || impl_->suspended_ || !impl_->scene_ || impl_->render(false);
}
bool LinuxCompositionPresenter::set_display_transform(std::shared_ptr<const color::DisplayTransform> transform) {
  auto& current=impl_->monitor_transform_;
  if (transform ? current && &current->transform()==transform.get() : !current) return true;
  bool accepted=true;
  try { current=transform ? std::make_unique<SkiaDisplayTransform>(std::move(transform)) : nullptr; }
  catch (const std::exception&) { current.reset(); accepted=false; }  // Present sRGB instead.
  const bool presented=!impl_->swapchain_ || impl_->suspended_ || !impl_->scene_ || impl_->render(false);
  return accepted && presented;
}
bool LinuxCompositionPresenter::set_hdr_preference(HdrPreference preference) {
  impl_->hdr_.set_preference(preference);
  return impl_->refresh_output_mode();
}
bool LinuxCompositionPresenter::set_hdr_peak_override(std::optional<float> nits) {
  return impl_->hdr_.set_peak_override(nits) && impl_->refresh_output_mode();
}
HdrOutputStatus LinuxCompositionPresenter::hdr_status() const { return impl_->hdr_.status(); }
bool LinuxCompositionPresenter::poll_display_output() {
  if (!impl_->healthy() || !impl_->hdr_.poll()) return false;
  (void)impl_->refresh_output_mode();
  return true;
}
bool LinuxCompositionPresenter::set_proof(color::ProofPresentation proof) {
  auto& current=impl_->proof_transform_;
  if (proof.lut ? current && current->presentation()==proof : !current) return true;
  bool accepted=true;
  try { current=proof.lut ? std::make_unique<SkiaProofTransform>(std::move(proof)) : nullptr; }
  catch (const std::exception&) { current.reset(); accepted=false; }  // Present unproofed instead.
  const bool presented=!impl_->swapchain_ || impl_->suspended_ || !impl_->scene_ || impl_->render(false);
  return accepted && presented;
}
bool LinuxCompositionPresenter::present_last_frame(double width,double height,double scale) {
  auto& impl=*impl_;
  if (!impl.swapchain_ || impl.suspended_ || !impl.scene_ || !impl.preview_source_ || impl.interactive_resize_ ||
      impl.logical_width_!=width || impl.logical_height_!=height || impl.device_scale_!=scale) return false;
  return impl.render(false);
}
application::ColorSampleRequest LinuxCompositionPresenter::request_working_samples(const std::vector<application::ColorSamplePoint>& points) { return impl_->request_working_samples(points); }
bool LinuxCompositionPresenter::begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects) { return impl_->begin_color_sample_snapshot(effects); }
void LinuxCompositionPresenter::end_color_sample_snapshot() { impl_->end_color_sample_snapshot(); }
void LinuxCompositionPresenter::poll_working_samples() { impl_->poll_working_samples(); }
std::uint64_t LinuxCompositionPresenter::working_color_revision() const { return impl_->working_color_revision(); }
void LinuxCompositionPresenter::observe_presentation_submissions(std::function<void(std::uint64_t)> observer) { impl_->feedback_.observe_submissions(std::move(observer)); }
void LinuxCompositionPresenter::enable_presentation_feedback() noexcept { impl_->feedback_.enable(); }
PresentationFeedbackStatus LinuxCompositionPresenter::poll_presentation_feedback() { return impl_->feedback_.poll(impl_->device_,impl_->swapchain_); }
void LinuxCompositionPresenter::enable_diagnostic_capture(bool enabled) noexcept { impl_->capture_=enabled; }
std::optional<DiagnosticGpuFrame> LinuxCompositionPresenter::consume_diagnostic_frame() { return std::exchange(impl_->diagnostic_,std::nullopt); }
void LinuxCompositionPresenter::simulate_safe_hresult_failure_for_proof() { (void)impl_->fail("Injected safe Vulkan presenter failure"); }
void LinuxCompositionPresenter::suspend_zero_extent() noexcept { impl_->suspended_=true; impl_->invalidate_color_samples(); }
PresenterMetrics LinuxCompositionPresenter::shutdown() noexcept { return impl_->shutdown(); }
bool LinuxCompositionPresenter::healthy() const noexcept { return impl_->healthy(); }
const std::string& LinuxCompositionPresenter::last_error() const noexcept { return impl_->last_error_; }
PresenterMetrics LinuxCompositionPresenter::metrics() const noexcept {
  auto metrics=impl_->metrics_;
  // Live, not per presentation: a playback cache builder may be the one compiling.
  metrics.particle_pipelines_preparing=particles3d::pipelines_preparing();
  return metrics;
}
PresenterResources LinuxCompositionPresenter::resources(bool app_textures) const noexcept {
  return canvas_resources(impl_->context_.get(),impl_->physical_,impl_->memory_budget_available_,app_textures);
}
bool LinuxCompositionPresenter::process_gpu_terminal() noexcept { return terminal_latch.load(); }
} // namespace vecto::renderer::linux_platform
