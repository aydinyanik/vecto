#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::core {
enum class LayoutEditAction { fit_item_frame, add_variant, duplicate_variant,
                              remove_variant, rename_variant };

enum class LayoutMode : std::uint8_t { anchored, row, column, grid, wrap };
enum class LayoutSizing : std::uint8_t { fixed, fill, hug, percentage };
enum class LayoutAlign : std::uint8_t { start, center, end };
enum class LayoutContent : std::uint8_t { keep_size, fit, cover, resize_frame, stretch, fill };
enum class LayoutTrackSizing : std::uint8_t { automatic, fixed, balanced };

struct LayoutTrack final {
  double size{100}, weight{1};
  friend bool operator==(const LayoutTrack&, const LayoutTrack&) = default;
};
inline constexpr std::size_t kMaxLayoutTracks = 4096;

struct LayoutSettings final {
  LayoutMode mode{LayoutMode::anchored};
  LayoutSizing width_policy{LayoutSizing::fill}, height_policy{LayoutSizing::fill};
  double width{640}, height{480};
  double width_percent{100}, height_percent{100};
  double min_width{}, min_height{}, max_width{1000000}, max_height{1000000};
  double padding_left{}, padding_top{}, padding_right{}, padding_bottom{};
  double gap{}, line_gap{};
  LayoutAlign main_align{LayoutAlign::start}, cross_align{LayoutAlign::start};
  std::int64_t columns{3};
  LayoutTrackSizing column_sizing{LayoutTrackSizing::automatic}, row_sizing{LayoutTrackSizing::automatic};
  // Ordinal track addresses remain stable when children move or the grid changes.
  // Missing entries use LayoutTrack defaults; dormant overrides retain their keys.
  std::vector<LayoutTrack> column_tracks, row_tracks;
  bool clip_content{};
  friend bool operator==(const LayoutSettings&, const LayoutSettings&) = default;
};

// Variant identity is independent of order and labels. The first matching enabled
// variant wins (inclusive minimum, exclusive maximum). Conditions use the definite
// containing frame, before any override, so selection cannot feed back on itself.
struct LayoutVariant final {
  std::string id;
  std::string name{"Variant"};
  bool enabled{true};
  double min_width{}, max_width{1000000};
  double min_aspect{}, max_aspect{1000000};
  LayoutSettings settings;
  friend bool operator==(const LayoutVariant&, const LayoutVariant&) = default;
};

struct LayoutIntent final {
  LayoutSettings settings;
  std::vector<LayoutVariant> variants;
  friend bool operator==(const LayoutIntent&, const LayoutIntent&) = default;
};

// Child-owned and retained when the object leaves a Layout. Enrollment captures
// only this declared measurement rectangle, never geometry or evaluated motion.
struct LayoutItemIntent final {
  bool initialized{}, managed{true}, stored_frame{};
  // Structural single-source wrapping, not a keyed parameter. The wrapper keeps
  // the source's Layout role while forwarding measurement/frame sizing to it.
  bool wraps_content{};
  LayoutAlign anchor_x{LayoutAlign::start}, anchor_y{LayoutAlign::start};
  LayoutSizing width_policy{LayoutSizing::hug}, height_policy{LayoutSizing::hug};
  double width{}, height{}, width_percent{100}, height_percent{100};
  double min_width{}, min_height{}, max_width{1000000}, max_height{1000000};
  double frame_x{}, frame_y{}, frame_width{}, frame_height{};
  LayoutContent content{LayoutContent::fill};
  friend bool operator==(const LayoutItemIntent&, const LayoutItemIntent&) = default;
};

} // namespace vecto::core
