#pragma once
struct AVFrame;

namespace vecto::application {
// A transient encoder surface, never document state or CPU-mapped pixels.
struct RecordingGpuFrame final {
  explicit RecordingGpuFrame(AVFrame* value) : frame(value) {}
  ~RecordingGpuFrame();
  RecordingGpuFrame(const RecordingGpuFrame&) = delete;
  AVFrame* frame;
};
// Blocks until all GPU work submitted so far on this surface (conversion and
// encode) has completed, via its timeline semaphore.
void wait_recording_gpu_frame(const RecordingGpuFrame& gpu);
} // namespace vecto::application
