#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>
struct AVFrame;

namespace vecto::application {
// Decoded frames kept for backward analysis. A request before every retained
// frame decodes the span from the preceding keyframe forward once; its frames
// (still in the codec's format, converted only when requested) then serve the
// following requests in decreasing order, so a long GOP is not re-decoded from
// its keyframe for every frame. The frames are reserved in the playback RAM
// ledger: up to a byte cap, from the ledger's free room (beyond a floor that
// may evict cached frames, like the decode-ahead ring). A span longer than the
// window keeps its latest frames; earlier ones are decoded again later.
class VideoReverseWindow final {
 public:
  // frame_limit: frames to keep at most (0: as many as the memory cap allows).
  explicit VideoReverseWindow(std::size_t frame_limit);
  ~VideoReverseWindow();
  VideoReverseWindow(const VideoReverseWindow&) = delete;
  VideoReverseWindow& operator=(const VideoReverseWindow&) = delete;
  // The retained frame the decoder chooses for `seconds` (the last frame
  // starting at or before it) and its successor (null after the stream's last
  // frame). Frames after that pair can no longer be requested and are released.
  // The pointers stay valid until the next call that changes the window.
  struct Match final { const AVFrame* frame{}; const AVFrame* next{}; };
  [[nodiscard]] std::optional<Match> find(double seconds);
  [[nodiscard]] bool empty() const noexcept { return frames_.empty(); }
  [[nodiscard]] double front_time() const noexcept { return frames_.front().time; }
  // Building a span: frames arrive in presentation order (ownership passes to
  // the window). Non-increasing times make the window unusable (irregular()).
  void begin_span();
  void push(AVFrame* frame, double time);
  // end_of_stream: the span's last frame is the stream's last frame. The span
  // joins the retained frames when its last frame is their first one again.
  void end_span(bool end_of_stream);
  [[nodiscard]] bool irregular() const noexcept { return irregular_; }
 private:
  struct FrameFree final { void operator()(AVFrame*) const noexcept; };
  struct Entry final { std::unique_ptr<AVFrame, FrameFree> frame; double time{}; };
  bool grow();
  void release_capacity();
  std::deque<Entry> frames_, span_;
  std::vector<std::shared_ptr<void>> blocks_; // ledger reservations, kBlockFrames each
  std::size_t frame_limit_{}, capacity_{};
  std::uint64_t frame_bytes_{};
  bool end_of_stream_{}, irregular_{}, exhausted_{};
};
// Codec frames an analysis reader decoded (a diagnostic for tests and benches).
class VideoDecodeStatistics {
 public:
  virtual ~VideoDecodeStatistics() = default;
  [[nodiscard]] virtual std::uint64_t decoded_frames() const noexcept = 0;
};
} // namespace vecto::application
