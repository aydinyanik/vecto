#include "vecto/application/workspace.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace vecto::application {

WorkspaceState default_workspace() noexcept { return {}; }

WorkspaceLayout evaluate_layout(int width, int height, const WorkspaceState& state) noexcept {
  const int safe_width = std::max(width, 320);
  const int safe_height = std::max(height, 240);
  constexpr int header_height = 36;
  constexpr int context_height = 54;
  constexpr int rail_width = 48;
  constexpr int status_height = 24;
  // Ruler + controls + the desktop's top/bottom timeline insets. Omitting the
  // insets makes the controls overlap the ruler's bottom cache strip.
  constexpr int transport_height = 66 + 45 + 2 + 2;
  constexpr int collapsed_dock_width = 44;
  const bool forced_right = safe_width < 1280;
  const bool right_collapsed = state.right_dock_collapsed || forced_right;
  // Outside Animation Mode the bottom panel holds only the Node Graph editor:
  // it takes no height while collapsed, since it has no transport strip.
  const bool forced_timeline = state.timeline_expanded && (safe_width < 960 || safe_height < 720);
  const bool timeline_expanded = state.timeline_expanded && !forced_timeline;
  const int dock_width = right_collapsed ? collapsed_dock_width
                                         : std::clamp(state.right_dock_width, 460, 760);
  const int timeline_height = timeline_expanded
      ? std::clamp(state.timeline_height, 300, std::max(300, safe_height - 234))
      : state.animation_mode ? transport_height : 0;
  const int title_anchor = safe_width / 2;
  const int title_width = 220;
  const int title_left = title_anchor - title_width / 2;
  const int search_right = safe_width - 16;
  const int maximum_search_width = std::max(88, search_right - (title_left + title_width + 16));
  const int search_width = std::min(safe_width >= 1440 ? 300 : 180, maximum_search_width);
  const int canvas_top = header_height + context_height;
  const int canvas_bottom = safe_height - status_height - timeline_height;

  WorkspaceLayout layout;
  layout.viewport_width = safe_width;
  layout.viewport_height = safe_height;
  layout.title_anchor_x = title_anchor;
  layout.title = {title_left, 0, title_width, header_height};
  layout.search = {search_right - search_width, 4, search_width, header_height - 8};
  layout.tool_rail = {0, canvas_top, rail_width, std::max(0, canvas_bottom - canvas_top)};
  layout.context_toolbar = {0, header_height, safe_width - dock_width, context_height};
  layout.canvas = {rail_width, canvas_top, std::max(0, safe_width - rail_width - dock_width),
                   std::max(0, canvas_bottom - canvas_top)};
  layout.right_dock = {safe_width - dock_width, header_height, dock_width,
                       std::max(0, canvas_bottom - header_height)};
  layout.timeline = {0, canvas_bottom, safe_width, timeline_height};
  layout.status = {0, safe_height - status_height, safe_width, status_height};
  layout.forced_right_collapse = forced_right;
  layout.forced_timeline_collapse = forced_timeline;
  return layout;
}

bool persist_workspace(const std::filesystem::path& path, const WorkspaceState& state,
                       std::string& error) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream) {
    error = path.string() + ": cannot write workspace";
    return false;
  }
  const auto snap = core::normalized_snap_preferences(state.snap_preferences);
  stream << "{\n  \"version\": 6,\n  \"right_dock_width\": " << state.right_dock_width
         << ",\n  \"object_manager_height\": " << state.object_manager_height
         << ",\n  \"timeline_height\": " << state.timeline_height
         << ",\n  \"right_dock_collapsed\": "
         << (state.right_dock_collapsed ? "true" : "false")
         << ",\n  \"animation_mode\": " << (state.animation_mode ? "true" : "false")
         << ",\n  \"timeline_expanded\": " << (state.timeline_expanded ? "true" : "false")
         << ",\n  \"object_manager_tab_active\": "
         << (state.object_manager_tab_active ? "true" : "false")
         << ",\n  \"active_panel\": " << static_cast<int>(state.active_panel)
         << ",\n  \"snap_enabled\": " << (snap.enabled ? "true" : "false")
         << ",\n  \"snap_curve_midpoints\": " << (snap.curve_midpoints ? "true" : "false")
         << ",\n  \"snap_curves\": " << (snap.curves ? "true" : "false")
         << ",\n  \"snap_tangents\": " << (snap.tangents ? "true" : "false")
         << ",\n  \"snap_points\": " << (snap.points ? "true" : "false")
         << ",\n  \"snap_object_centers\": " << (snap.object_centers ? "true" : "false")
         << ",\n  \"snap_orthogonal\": " << (snap.orthogonal ? "true" : "false")
         << ",\n  \"snap_angles\": " << (snap.angles ? "true" : "false")
         << ",\n  \"snap_angle_increment\": " << snap.angle_increment_degrees
         << ",\n  \"snap_grid\": " << (snap.grid ? "true" : "false")
         << ",\n  \"snap_grid_size\": " << snap.grid_size
         << ",\n  \"snap_show_grid\": " << (snap.show_grid ? "true" : "false")
         << ",\n  \"snap_show_rulers\": " << (snap.show_rulers ? "true" : "false")
         << ",\n  \"show_layout_guides\": " << (snap.show_layout_guides ? "true" : "false")
         << ",\n  \"snap_object_bounds\": " << (snap.object_bounds ? "true" : "false")
         << ",\n  \"snap_object_spacing\": " << (snap.object_spacing ? "true" : "false")
         << ",\n  \"snap_padding\": " << (snap.padding ? "true" : "false")
         << ",\n  \"snap_layout_guides\": " << (snap.layout_guides ? "true" : "false")
         << ",\n  \"snap_text_baselines\": " << (snap.text_baselines ? "true" : "false")
         << ",\n  \"snap_joints\": " << (snap.joints ? "true" : "false")
         << ",\n  \"snap_bones\": " << (snap.bones ? "true" : "false")
         << "\n}\n";
  if (!stream) {
    error = path.string() + ": failed while writing workspace";
    return false;
  }
  return true;
}

bool restore_workspace(const std::filesystem::path& path, WorkspaceState& state,
                       std::string& error) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    error = path.string() + ": cannot read workspace";
    return false;
  }
  std::ostringstream text;
  text << stream.rdbuf();
  const auto source = text.str();
  auto integer = [&](std::string_view key, int& output) {
    const auto marker = std::string("\"") + std::string(key) + "\": ";
    const auto begin = source.find(marker);
    if (begin == std::string::npos) return false;
    try {
      std::size_t used{};
      output = std::stoi(source.substr(begin + marker.size()), &used);
      return used != 0;
    } catch (...) {
      return false;
    }
  };
  auto number = [&](std::string_view key, double& output) {
    const auto marker = std::string("\"") + std::string(key) + "\": ";
    const auto begin = source.find(marker);
    if (begin == std::string::npos) return false;
    try {
      std::size_t used{};
      output = std::stod(source.substr(begin + marker.size()), &used);
      return used != 0 && std::isfinite(output);
    } catch (...) {
      return false;
    }
  };
  auto boolean = [&](std::string_view key, bool& output) {
    const auto marker = std::string("\"") + std::string(key) + "\": ";
    const auto begin = source.find(marker);
    if (begin == std::string::npos) return false;
    const auto value = source.substr(begin + marker.size(), 5);
    if (value.starts_with("true")) output = true;
    else if (value.starts_with("false")) output = false;
    else return false;
    return true;
  };
  int version{};
  int panel{};
  WorkspaceState restored;
  if (!integer("version", version) || (version < 1 || version > 6) ||
      !integer("right_dock_width", restored.right_dock_width) ||
      (version >= 2 && !integer("object_manager_height", restored.object_manager_height)) ||
      !integer("timeline_height", restored.timeline_height) ||
      !boolean("right_dock_collapsed", restored.right_dock_collapsed) ||
      (version >= 5 && !boolean("animation_mode", restored.animation_mode)) ||
      !boolean("timeline_expanded", restored.timeline_expanded) ||
      !boolean("object_manager_tab_active", restored.object_manager_tab_active) ||
      !integer("active_panel", panel) || panel < 0 || panel > static_cast<int>(Panel::status)) {
    error = path.string() + ": invalid workspace schema";
    return false;
  }
  if (version < 5) restored.animation_mode = restored.timeline_expanded;
  if (version >= 3) {
    auto& snap = restored.snap_preferences;
    if (!boolean("snap_enabled", snap.enabled) ||
        !boolean("snap_curve_midpoints", snap.curve_midpoints) ||
        !boolean("snap_curves", snap.curves) ||
        !boolean("snap_tangents", snap.tangents) ||
        !boolean("snap_points", snap.points) ||
        !boolean("snap_object_centers", snap.object_centers) ||
        !boolean("snap_orthogonal", snap.orthogonal) ||
        !boolean("snap_angles", snap.angles) ||
        !number("snap_angle_increment", snap.angle_increment_degrees) ||
        !boolean("snap_grid", snap.grid) ||
        !number("snap_grid_size", snap.grid_size) ||
        !boolean("snap_show_grid", snap.show_grid) ||
        !boolean("snap_show_rulers", snap.show_rulers) ||
        !boolean("show_layout_guides", snap.show_layout_guides) ||
        !boolean("snap_object_bounds", snap.object_bounds) ||
        !boolean("snap_object_spacing", snap.object_spacing) ||
        !boolean("snap_layout_guides", snap.layout_guides) ||
        !boolean("snap_text_baselines", snap.text_baselines)) {
      error = path.string() + ": invalid snapping workspace schema";
      return false;
    }
    if (version >= 4 && !boolean("snap_padding", snap.padding)) {
      error = path.string() + ": invalid padding snapping workspace schema";
      return false;
    }
    if (version >= 6 && (!boolean("snap_joints", snap.joints) || !boolean("snap_bones", snap.bones))) {
      error = path.string() + ": invalid rig snapping workspace schema";
      return false;
    }
    snap = core::normalized_snap_preferences(snap);
  }
  restored.right_dock_width = std::clamp(restored.right_dock_width, 460, 760);
  restored.object_manager_height = std::clamp(restored.object_manager_height, 120, 1200);
  restored.timeline_height = std::clamp(restored.timeline_height, 45, 16384);
  restored.active_panel = static_cast<Panel>(panel);
  state = restored;
  return true;
}

void resize_right_dock(WorkspaceState& state, int delta) noexcept {
  state.right_dock_width = std::clamp(state.right_dock_width + delta, 460, 760);
  state.right_dock_collapsed = false;
}

void resize_object_manager(WorkspaceState& state, int delta,
                           int available_height) noexcept {
  const int maximum = std::max(120, available_height - 120);
  state.object_manager_height =
      std::clamp(state.object_manager_height + delta, 120, maximum);
}

void select_dock_tab(WorkspaceState& state, bool object_manager) noexcept {
  state.object_manager_tab_active = object_manager;
  state.active_panel = object_manager ? Panel::object_manager : Panel::attributes;
}

void resize_timeline(WorkspaceState& state, int delta, int viewport_height) noexcept {
  const auto desired = static_cast<std::int64_t>(state.timeline_height) + delta;
  state.timeline_height = static_cast<int>(std::clamp<std::int64_t>(
      desired, 300, std::max(300, viewport_height - 234)));
}

void toggle_right_dock(WorkspaceState& state) noexcept {
  state.right_dock_collapsed = !state.right_dock_collapsed;
}

void toggle_timeline(WorkspaceState& state) noexcept {
  state.timeline_expanded = !state.timeline_expanded;
}

FocusLoop::FocusLoop(std::size_t control_count) noexcept : count_(std::max<std::size_t>(1, control_count)) {}
std::size_t FocusLoop::current() const noexcept { return current_; }
std::size_t FocusLoop::next() noexcept {
  current_ = (current_ + 1) % count_;
  return current_;
}
std::size_t FocusLoop::previous() noexcept {
  current_ = (current_ + count_ - 1) % count_;
  return current_;
}

bool canvas_shortcut_allowed(const ShortcutContext& context) noexcept {
  return !context.typing && !context.ime_composing && !context.popover_open;
}

}  // namespace vecto::application
