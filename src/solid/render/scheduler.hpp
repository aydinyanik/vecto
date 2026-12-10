#pragma once
// The path tracer's render worker. The UI submits SolidFrameInputs and presents
// completed frames; neither call waits for rendering.
#include "render.hpp"
#include "render_budget.hpp"
#include "solid_frame_input.hpp"
#include "scheduler_queue.hpp"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace vecto::solid {
double monotonic_seconds();
struct FrameStats {
  std::uint64_t generation{};
  unsigned samples{};
  SamplingProgress sampling;
  double batch_ms{}, present_ms{}, input_age_ms{}; // CPU: longest slice in this completed sample
  std::size_t allocated_bytes{};
  std::string device;
  bool denoised{};
  double denoise_ms{};
  unsigned width{}, height{};
  unsigned film_width{}, film_height{};
  unsigned resolution_divisor{1};
  double input_seconds{}, admitted_seconds{}, completed_seconds{};
  double input_to_admission_ms{}, admission_to_handoff_ms{}, completion_to_handoff_ms{};
  double newest_pending_age_ms{};
  double mesh_build_ms{}, scene_upload_ms{};
  unsigned mesh_rebuilds{}, gpu_mesh_rebuilds{}, basis_rebuilds{}, gpu_texture_uploads{};
  std::size_t cached_mesh_bytes{};
  PreviewDevice requested_device{PreviewDevice::automatic}, active_device{PreviewDevice::nvidia};
  std::string fallback_reason{};
  unsigned cpu_threads{};
  double sample_ms{};
  unsigned cpu_denoise_cancellations{};
  double cpu_last_cancel_ms{};
  std::uint64_t gpu_buffer_allocations{};
  double backend_initialization_ms{};
};
// A presentation ring the canvas shares with the worker: Vulkan images and their
// ready/released semaphores, exported as file descriptors (closed on destruction;
// the worker imports duplicates). Immutable once handed to set_ring().
struct PresentRing {
  struct Slot {
    int memory_fd{-1}; std::size_t bytes{}; bool dedicated{true}; int ready_fd{-1}, released_fd{-1};
    std::shared_ptr<void> allocation{};
  };
  std::uint64_t id{};                       // Unique per ring, never zero.
  unsigned width{}, height{};
  std::array<unsigned char,16> device_uuid{}; // The Vulkan device that owns the images.
  std::vector<Slot> handles; // Not `slots`: a Qt keyword macro.
  PresentRing() = default;
  PresentRing(const PresentRing&) = delete;
  PresentRing& operator=(const PresentRing&) = delete;
  ~PresentRing();
};
// A slot of a ring.
struct RingSlot {
  std::uint64_t ring{};
  unsigned slot{};
  friend bool operator==(const RingSlot&, const RingSlot&) = default;
};
// One completed frame handed to the canvas.
struct PresentedFrame {
  FrameStats stats;
  std::shared_ptr<const SolidFrameCompletion> completion;
  // Set when CUDA wrote the frame into this offered slot and its ready semaphore
  // was signalled by that very submission; the presenter must wait for it once.
  std::optional<RingSlot> written;
  // Otherwise the frame as host F16 pixels (stats.width x stats.height): the CPU
  // backend, or an NVIDIA device that is not the presenter's (an explicit download
  // on the worker).
  std::vector<DisplayPixel> host;
  std::shared_ptr<RenderBudget::Reservation> reservation;
};
// The UI side never waits for the worker: it swaps requests, offers released ring
// slots and adopts completed frames. Everything that touches CUDA, the CPU team or
// host downloads runs on the worker, outside the handoff lock, which guards only
// metadata. Each layer has one latest submission; regional prefix updates coalesce
// independently. Generations and retirement are compared within their layer key.
// Backend selection retains each film's accumulation across scheduling turns.
class Scheduler {
public:
  // `memory` is the ledger total for every film, scene and handoff of this worker.
  explicit Scheduler(std::size_t memory=kDefaultRenderBudget);
  explicit Scheduler(std::shared_ptr<RenderBudget>);
  [[nodiscard]] const std::shared_ptr<RenderBudget>& budget() const noexcept {return budget_;}
  ~Scheduler();
  void submit(SolidFrameInput);
  // A submission without primary_region prepares the layer for update_region().
  void submit_layer(SolidFrameInput);
  bool update_region(const LayerRenderKey&, PrimaryRegionInput);
  void suspend(const LayerRenderKey&, bool suspended = true);
  void retire(const LayerRenderKey&, std::uint64_t retirement);
  [[nodiscard]] std::optional<LayerRenderStatus> status(const LayerRenderKey&) const;
  // Shares `ring` (null: none) for NVIDIA frames. Returns the slots of the previous
  // ring that were offered and not taken: they were never written.
  std::vector<unsigned> set_ring(std::shared_ptr<const PresentRing> ring);
  // Vulkan released `slot` of the current ring: the worker may write it once. A slot
  // the worker takes comes back exactly once, written (PresentedFrame::written) or
  // lost (take()).
  void offer(std::uint64_t ring, unsigned slot);
  // Never blocks. `busy`: the worker briefly holds the handoff lock (retry shortly).
  // `lost` receives slots the worker took but could not present; their semaphores are
  // in an unknown state (never wait for or offer them).
  enum class Take { none, frame, busy };
  Take take(PresentedFrame&, std::vector<RingSlot>& lost);
  // Called on the worker, outside its lock, when a frame is ready, a taken slot was
  // lost, or the status or an error changed. It must only schedule work (for
  // example queue a UI callback).
  void set_ready_callback(std::function<void()>);
  void stop();
  std::string error() const;
  std::string scene_error() const;
  std::string status() const;
  // Why the environment of the newest admitted request is missing (empty when decoded).
  std::string environment_error() const;
private:
  std::shared_ptr<RenderBudget> budget_;
  void submit_request(SolidFrameInput, bool render);
  void run();
  void changed();
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  SchedulerQueue requests_;
  std::vector<RenderSceneKey> retired_scenes_;
  std::vector<RenderFilmKey> retired_films_;
  std::shared_ptr<const PresentRing> ring_;
  std::vector<unsigned> offered_;
  std::vector<RingSlot> lost_;
  std::string error_, scene_error_, environment_error_, status_{"Initializing path tracer…"};
  std::function<void()> ready_callback_;
  std::deque<PresentedFrame> completed_;
  bool ready_{}, stopping_{}, unpresented_{};
  std::jthread worker_;
};
}
