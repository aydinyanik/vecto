#pragma once
// Point, Rect, AffineTransform; reached by path so every target that includes Vecto's
// headers finds it without the runtime's include directory.
#include "../../../runtime/solver/include/vecto/core/value_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace vecto::core {
// An interned id: a 32-bit handle into a process-wide, append-only text table.
// Equal texts share one handle, so copies, comparisons and hashes are integer
// operations. The text is needed only for serialization, I/O and display; the
// handle is process-local and must never be persisted or used for ordering.
struct Uuid final {
  Uuid() = default;
  explicit Uuid(std::string_view text);
  [[nodiscard]] const std::string& text() const noexcept;
  [[nodiscard]] bool empty() const noexcept { return handle_ == 0; }
  [[nodiscard]] std::uint32_t handle() const noexcept { return handle_; }
  friend bool operator==(Uuid, Uuid) = default;
private:
  std::uint32_t handle_{};
};
[[nodiscard]] Uuid make_uuid_v7();
[[nodiscard]] bool is_uuid_v7(std::string_view value) noexcept;
// Point, Rect and AffineTransform: vecto/core/value_types.hpp (shared with the game runtime).
} // namespace vecto::core

template <> struct std::hash<vecto::core::Uuid> {
  std::size_t operator()(vecto::core::Uuid id) const noexcept { return id.handle(); }
};
