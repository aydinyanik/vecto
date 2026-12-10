#pragma once
// The deleted points of a Gaussian Splat capture (gaussian-splats.md section 12): one bit per
// splat of the linked file, in file order. This is authored intent on the object; the file is
// never rewritten, so undo, another object linked to the same file and a later Replace all see
// the whole capture. Immutable and shared: copying an intent copies a pointer.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class SplatPointMask final {
 public:
  SplatPointMask() = default;
  // `bits` holds bit i of the file's splat i at word i / 64; `count` is the file's splat count.
  // Bits past `count` are ignored.
  SplatPointMask(std::vector<std::uint64_t> bits, std::size_t count);

  // Nothing is deleted.
  [[nodiscard]] bool empty() const noexcept { return !data_; }
  // The splats of the file this mask was made for (0 when empty).
  [[nodiscard]] std::size_t count() const noexcept { return data_ ? data_->count : 0; }
  [[nodiscard]] std::size_t deleted() const noexcept { return data_ ? data_->deleted : 0; }
  [[nodiscard]] bool test(std::size_t index) const noexcept {
    return data_ && index < data_->count && ((data_->bits[index / 64] >> (index % 64)) & 1u) != 0;
  }
  // Identifies the content (not persisted): the key of the capture shown without these points.
  [[nodiscard]] std::uint64_t digest() const noexcept { return data_ ? data_->digest : 0; }

  // This mask with more points deleted. `shown` are ascending indices among the points that are
  // still shown (the splats of a capture of `count` splats that this mask does not delete).
  [[nodiscard]] SplatPointMask with_deleted(std::span<const std::uint32_t> shown, std::size_t count) const;

  // Document text (run lengths, base64) and back; none for malformed text.
  [[nodiscard]] std::string encode() const;
  [[nodiscard]] static std::optional<SplatPointMask> decode(std::string_view text);

  friend bool operator==(const SplatPointMask& a, const SplatPointMask& b) noexcept;

 private:
  struct Data final {
    std::vector<std::uint64_t> bits;
    std::size_t count{};
    std::size_t deleted{};
    std::uint64_t digest{};
  };
  std::shared_ptr<const Data> data_;
};

}  // namespace vecto::core
