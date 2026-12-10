#pragma once

#include "vecto/core/snapping.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace vecto::application {

struct LogicalRect final {
  int x{};
  int y{};
  int width{};
  int height{};
  friend bool operator==(LogicalRect, LogicalRect) = default;
};

enum class Panel : std::uint8_t { tool_rail, canvas, object_manager, attributes, timeline, status };

struct WorkspaceState final {
  int right_dock_width{480};
  int object_manager_height{320};
  int timeline_height{36};
  bool right_dock_collapsed{};
  bool animation_mode{};
  bool timeline_expanded{};
  bool object_manager_tab_active{true};
  Panel active_panel{Panel::canvas};
  core::SnapPreferences snap_preferences{};
  friend bool operator==(const WorkspaceState&, const WorkspaceState&) = default;
};

struct WorkspaceLayout final {
  int viewport_width{};
  int viewport_height{};
  int title_anchor_x{};
  LogicalRect title{};
  LogicalRect search{};
  LogicalRect tool_rail{};
  LogicalRect context_toolbar{};
  LogicalRect canvas{};
  LogicalRect right_dock{};
  LogicalRect timeline{};
  LogicalRect status{};
  bool forced_right_collapse{};
  bool forced_timeline_collapse{};
};

inline constexpr std::array<const char*, 6> kCreationCategories{
    "Objects", "Modifiers", "Generators", "Effectors", "Fields", "FX"};

[[nodiscard]] WorkspaceState default_workspace() noexcept;
[[nodiscard]] WorkspaceLayout evaluate_layout(int width, int height,
                                               const WorkspaceState& state) noexcept;
[[nodiscard]] bool persist_workspace(const std::filesystem::path& path,
                                     const WorkspaceState& state, std::string& error);
[[nodiscard]] bool restore_workspace(const std::filesystem::path& path,
                                      WorkspaceState& state, std::string& error);
void resize_right_dock(WorkspaceState& state, int delta) noexcept;
void resize_object_manager(WorkspaceState& state, int delta,
                           int available_height) noexcept;
void resize_timeline(WorkspaceState& state, int delta, int viewport_height) noexcept;
void select_dock_tab(WorkspaceState& state, bool object_manager) noexcept;
void toggle_right_dock(WorkspaceState& state) noexcept;
void toggle_timeline(WorkspaceState& state) noexcept;

class FocusLoop final {
 public:
  explicit FocusLoop(std::size_t control_count) noexcept;
  [[nodiscard]] std::size_t current() const noexcept;
  [[nodiscard]] std::size_t next() noexcept;
  [[nodiscard]] std::size_t previous() noexcept;

 private:
  std::size_t count_{1};
  std::size_t current_{};
};

struct ShortcutContext final {
  bool typing{};
  bool ime_composing{};
  bool popover_open{};
};

[[nodiscard]] bool canvas_shortcut_allowed(const ShortcutContext& context) noexcept;

}  // namespace vecto::application
