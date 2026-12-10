#pragma once
#include <array>
#include <cstdint>
namespace vecto::core {
// Stable source identity: timestamp ticks, never an index into a tracked range.
struct ImagePixels;
struct SourceImageDomain final {
  std::uint32_t width{}, height{};
  int orientation{1}, aspect_num{1}, aspect_den{1};
  std::array<int, 6> window{}; // data x/y, full x/y/width/height
  friend bool operator==(const SourceImageDomain&, const SourceImageDomain&) = default;
};
struct SourceFrameId final {
  std::int64_t pts{}, end_pts{};
  std::int32_t time_base_num{1}, time_base_den{1};
  std::int32_t stream{};
  std::int64_t origin_pts{}; // sequence file number at source time zero
  [[nodiscard]] double seconds() const noexcept;
  [[nodiscard]] double end_seconds() const noexcept;
  // Source origin maps identity to clip-relative time; it is not part of the ID.
  friend bool operator==(const SourceFrameId& a, const SourceFrameId& b) {
    return a.pts == b.pts && a.end_pts == b.end_pts && a.time_base_num == b.time_base_num &&
        a.time_base_den == b.time_base_den && a.stream == b.stream;
  }
};
// A displayed footage plate: its source frame and decoded image domain. Resident
// cached frames keep this without their pixels (DrawItem::image_plate).
struct SourcePlate final {
  SourceFrameId frame;
  SourceImageDomain domain;
};
[[nodiscard]] SourceImageDomain tracking_image_domain(const ImagePixels&);
} // namespace vecto::core
