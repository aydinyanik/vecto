#pragma once

#include <windows.h>

namespace vecto::renderer::windows {

struct EventHandle final {
  HANDLE value{};
  ~EventHandle() { reset(); }
  EventHandle() = default;
  EventHandle(const EventHandle&) = delete;
  EventHandle& operator=(const EventHandle&) = delete;
  [[nodiscard]] HANDLE detach() noexcept {
    const HANDLE detached = value;
    value = nullptr;
    return detached;
  }
  void reset(HANDLE replacement = nullptr) noexcept {
    if (value) CloseHandle(value);
    value = replacement;
  }
};

}  // namespace vecto::renderer::windows
