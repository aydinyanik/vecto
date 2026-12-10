#pragma once
#include "vecto/core/image_intent.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::application {
struct CaptureArea final { int x{}, y{}, width{}, height{}; };
struct CaptureTarget final {
  std::uint64_t window{}; // Zero selects a physical-pixel desktop region.
  std::string name;
  CaptureArea area;
  std::vector<std::uint64_t> excluded_windows;
};
struct RecordingGpuFrame;
struct CaptureFrame final {
  unsigned width{}, height{};
  std::vector<std::uint8_t> bgra;
  std::chrono::steady_clock::time_point captured_at{};
  std::shared_ptr<RecordingGpuFrame> gpu;
};
struct RecordingResult;
class NativeCapture {
 public:
  virtual ~NativeCapture() = default;
  virtual CaptureFrame grab() = 0;
  // Reuse the encoder's previous buffer. Portal capture swaps ownership here.
  virtual void grab_into(CaptureFrame& frame) { frame = grab(); }
  virtual void begin_input(const std::filesystem::path&, const core::Uuid&,
                           std::chrono::steady_clock::time_point) {}
  virtual void drain_input() {}
  virtual std::uint64_t finish_input() { return 0; }
  virtual void describe(RecordingResult&) {}
  virtual bool portal_input() const { return false; }
  virtual std::string source_name() { return {}; }
  virtual void refresh_after(std::chrono::steady_clock::time_point) {}
  virtual bool use_cpu(const std::string&) { return false; }
};
std::vector<CaptureTarget> recording_targets(std::span<const std::uint64_t> excluded);
std::unique_ptr<NativeCapture> open_capture(const CaptureTarget&, bool include_cursor);
// Temporary native window changes. Client dimensions are physical pixels, never
// a crop/scale request. Explicit restore reports failures; destruction retries.
class RecordingWindow final {
 public:
  explicit RecordingWindow(std::uint64_t window);
  ~RecordingWindow();
  CaptureArea area() const;
  bool can_hide_title_bar() const;
  CaptureArea configure(int width, int height, bool hide_title_bar);
  void restore();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
// A separate native connection owns the global registration; poll on the UI
// thread, then post stop to the session. Construction fails on a conflicting chord.
class RecordingHotkey final {
 public:
  RecordingHotkey();
  ~RecordingHotkey();
  bool activated();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
struct RecordingResult final {
  double duration_seconds{};
  std::uint64_t frames{}, missed_frames{};
  core::Uuid take;
  std::uint64_t input_records{};
  bool wayland{};
  unsigned width{}, height{}, source_type{}, stream_width{}, stream_height{};
  CaptureArea logical_source, pixel_region;
  std::string encoder{"libaom-av1"}, frame_transport{"shm"}, fallback_reason;
  std::uint64_t bitrate{};
  std::uint64_t duplicated_frames{};
};
// Stream to a private take. Stop finalizes a decodable file; it does not publish
// or import. Input buffers and encoder queues are independent of take duration.
RecordingResult record_video(const CaptureTarget&, bool include_cursor, unsigned fps,
    const std::filesystem::path&, std::stop_token,
    const std::function<void(const RecordingResult&)>& progress = {});
// A portal-authorized stream supplies cursor metadata and application-local clicks.
RecordingResult record_video(NativeCapture&, unsigned fps, const std::filesystem::path&,
    std::stop_token, const std::function<void(const RecordingResult&)>& progress = {});
core::ImageIntent open_recorded_video(const std::filesystem::path&, std::stop_token = {});
std::filesystem::path publish_recording(const std::filesystem::path& temporary_video,
    const std::filesystem::path& take_directory, const RecordingResult&, bool cursor_baked,
    std::stop_token = {});
} // namespace vecto::application
