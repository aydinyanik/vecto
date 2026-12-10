#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace vecto::application {

enum class CoordinateSpace : std::uint8_t { logical_dip, physical_pixel };

struct PhysicalSize {
  std::uint32_t width{};
  std::uint32_t height{};

  [[nodiscard]] bool empty() const noexcept { return width == 0 || height == 0; }
  friend bool operator==(PhysicalSize, PhysicalSize) = default;
};

enum class InputKind : std::uint8_t {
  pointer_move,
  pointer_press,
  pointer_release,
  wheel,
  key_press,
  key_release,
  focus_in,
  focus_out,
};

struct InputEvent {
  InputKind kind{};
  CoordinateSpace space{CoordinateSpace::logical_dip};
  double x{};
  double y{};
  double delta_x{};
  double delta_y{};
  std::uint32_t key{};
  std::uint32_t modifiers{};
  std::uint64_t sequence{};
};

struct ProofColor {
  std::uint8_t red{};
  std::uint8_t green{};
  std::uint8_t blue{};
  std::uint8_t alpha{255};
};

struct ProofRect {
  float x{};
  float y{};
  float width{};
  float height{};
  float corner_radius{};
  ProofColor fill{};
};

struct ProofScene {
  ProofColor canvas;
  ProofRect artboard;
  std::array<ProofRect, 2> accents;
  std::string_view label;
};

[[nodiscard]] const ProofScene& immutable_composition_proof_scene() noexcept;

class ProofInputModel final {
 public:
  void accept(InputEvent event) noexcept;
  [[nodiscard]] std::uint64_t event_count() const noexcept;
  [[nodiscard]] const InputEvent& last_event() const noexcept;

 private:
  InputEvent last_{};
  std::uint64_t count_{};
};

enum class PresentationAction : std::uint8_t {
  no_change,
  suspend_zero_extent,
  retain_and_scale,
  stage_replacement,
};

class CompositionResizePolicy final {
 public:
  [[nodiscard]] PresentationAction observe(PhysicalSize requested) noexcept;
  void committed(PhysicalSize size) noexcept;
  [[nodiscard]] PhysicalSize active_size() const noexcept;
  [[nodiscard]] PhysicalSize pending_size() const noexcept;

 private:
  PhysicalSize active_{};
  PhysicalSize pending_{};
};

class GenerationBudget final {
 public:
  static constexpr std::uint32_t max_active = 1;
  static constexpr std::uint32_t max_staging = 1;
  static constexpr std::uint32_t max_retiring = 1;

  [[nodiscard]] bool begin_staging() noexcept;
  void cancel_staging() noexcept;
  [[nodiscard]] bool commit_staging() noexcept;
  void retire_completed() noexcept;
  void reset() noexcept;
  [[nodiscard]] std::uint32_t active() const noexcept;
  [[nodiscard]] std::uint32_t staging() const noexcept;
  [[nodiscard]] std::uint32_t retiring() const noexcept;

 private:
  std::uint32_t active_{};
  std::uint32_t staging_{};
  std::uint32_t retiring_{};
};

}  // namespace vecto::application
