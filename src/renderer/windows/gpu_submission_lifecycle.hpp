#pragma once

#include <cstdint>

namespace vecto::renderer::windows {

// Framework-free state used by the native presenter and its focused fault tests.
// A submitted generation is never releasable unless its queue fence is known complete.
class GpuSubmissionLifecycle final {
 public:
  void submitted() noexcept { submitted_ = true; }

  [[nodiscard]] bool fenced(std::uint64_t value) noexcept {
    if (!submitted_ || value == 0) {
      return false;
    }
    fence_value_ = value;
    return true;
  }

  void presented() noexcept { presented_ = true; }
  void content_set() noexcept { content_set_ = true; }
  void composition_committed() noexcept { composition_committed_ = true; }

  [[nodiscard]] bool submitted_work() const noexcept { return submitted_; }
  [[nodiscard]] std::uint64_t fence_value() const noexcept { return fence_value_; }
  [[nodiscard]] bool presented_frame() const noexcept { return presented_; }
  [[nodiscard]] bool content_was_set() const noexcept { return content_set_; }
  [[nodiscard]] bool committed_content() const noexcept { return composition_committed_; }

  [[nodiscard]] bool releasable(std::uint64_t completed_fence) const noexcept {
    return !submitted_ || (fence_value_ != 0 && completed_fence >= fence_value_);
  }

 private:
  std::uint64_t fence_value_{};
  bool submitted_{};
  bool presented_{};
  bool content_set_{};
  bool composition_committed_{};
};

}  // namespace vecto::renderer::windows
