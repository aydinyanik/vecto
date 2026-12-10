#include "vecto/platform/environment.hpp"
#include "tracking_list_model.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "attribute_tooltips.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <QtCore/QMetaObject>
#include <QtCore/QMimeData>
#include <QtWidgets/QWidget>
#include <QtGui/QColor>
#include <QtGui/QPalette>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace vecto::ui::windows {
namespace {
using Status = TrackingListModel::Status;
QString status_text(Status status) {
  switch (status) {
    case Status::tracked: return QStringLiteral("Tracked");
    case Status::older: return QStringLiteral("Older than key");
    case Status::lost: return QStringLiteral("Lost");
    case Status::excluded: return QStringLiteral("Excluded");
    case Status::pending: return QStringLiteral("Pending");
    case Status::changed: return QStringLiteral("Footage changed");
    case Status::not_tracked: break;
  }
  return QStringLiteral("Not tracked");
}
double luminance(const QColor& color) {
  const auto channel = [](double v) { return v <= .03928 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
  return .2126 * channel(color.redF()) + .7152 * channel(color.greenF()) + .0722 * channel(color.blueF());
}
double contrast(const QColor& a, const QColor& b) {
  const auto x = luminance(a), y = luminance(b);
  return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
// Status glyph tint. The semantic hues keep their meaning in every theme (as the shared
// theme mapping keeps saturated status colors); each tint's lightness follows the list's
// themed background until it reads at 4.5:1. Neutral "not tracked" uses the shared
// tonal mapping.
QColor status_color(Status status, const QColor& background) {
  if (status == Status::not_tracked || status == Status::excluded) return theme_color(QColor("#9A9EA6"));
  QColor tint;
  switch (status) {
    case Status::lost: tint = QColor("#FF7272"); break;
    case Status::older: tint = QColor("#D7B48C"); break;
    case Status::pending: tint = QColor("#8AB4F8"); break;
    case Status::changed: tint = QColor("#F0A23C"); break;
    default: tint = QColor("#8FD49A"); break;
  }
  const bool darken = luminance(background) > .18;
  float hue{}, saturation{}, lightness{}, alpha{};
  tint.getHslF(&hue, &saturation, &lightness, &alpha);
  for (int step = 0; step < 40 && contrast(tint, background) < 4.5; ++step) {
    lightness = std::clamp(lightness + (darken ? -.025f : .025f), 0.f, 1.f);
    tint = QColor::fromHslF(hue, saturation, lightness, alpha);
  }
  return tint;
}
// Natural, case-insensitive order: "Point 2" sorts before "Point 10".
int natural_compare(const QString& a, const QString& b) {
  qsizetype i{}, j{};
  while (i < a.size() && j < b.size()) {
    if (a[i].isDigit() && b[j].isDigit()) {
      auto i_end = i, j_end = j;
      while (i_end < a.size() && a[i_end] == u'0') ++i_end;
      while (j_end < b.size() && b[j_end] == u'0') ++j_end;
      auto i_digits = i_end, j_digits = j_end;
      while (i_digits < a.size() && a[i_digits].isDigit()) ++i_digits;
      while (j_digits < b.size() && b[j_digits].isDigit()) ++j_digits;
      if (i_digits - i_end != j_digits - j_end) return i_digits - i_end < j_digits - j_end ? -1 : 1;
      for (; i_end < i_digits; ++i_end, ++j_end) if (a[i_end] != b[j_end]) return a[i_end] < b[j_end] ? -1 : 1;
      i = i_digits; j = j_digits; continue;
    }
    const auto x = a[i].toCaseFolded(), y = b[j].toCaseFolded();
    if (x != y) return x < y ? -1 : 1;
    ++i; ++j;
  }
  return i < a.size() ? 1 : j < b.size() ? -1 : 0;
}
QIcon status_icon(Status status, const QColor& background) {
  static constexpr std::array<std::u16string_view, 7> names{u"circle-dashed", u"check", u"history", u"circle-x", u"eye-closed", u"hourglass",
      u"circle-alert"};
  const auto name = names[static_cast<std::size_t>(status)];
  return ui_icon(QStringView(name.data(), qsizetype(name.size())), {14, 14}, status_color(status, background).name().toLatin1());
}
} // namespace
TrackingListModel::TrackingListModel(core::EditorServices& editor, QObject* parent) : QAbstractTableModel(parent), editor_(editor) {}
void TrackingListModel::refresh(core::Uuid tracker_id) {
  const auto& document = editor_.session.document();
  const auto* tracker = document.motion_tracking.find(tracker_id);
  const auto* image = tracker ? document.raster.find_image(document.motion_tracking.footage(tracker_id)) : nullptr;
  const double fps = image && image->video ? image->video->frames_per_second : 0;
  const int validity = tracker && tracker->frames ? static_cast<int>(core::tracking_validity(*tracker, image)) : -1;
  const void* frames = tracker ? tracker->frames.get() : nullptr;
  auto exclusion = tracker ? editor_.tracking.exclusion(tracker_id) : nullptr; // same object while unchanged
  const auto inputs = tracker ? editor_.tracking.analysis_inputs(tracker_id) : core::TrackingAnalysisInputs{};
  const void* solve = tracker ? tracker->solve.get() : nullptr; // a new solve changes every row's solve columns
  const bool full = tracker_id != tracker_ || frames != frames_ || fps != fps_ || validity != validity_ || exclusion != exclusion_ ||
      inputs != inputs_ || solve != solve_;
  // Pages shared with the rows' source are unchanged: reuse their cached rows.
  std::unordered_map<const void*, std::size_t> reusable;
  if (!full) for (std::size_t p = 0; p < pages_.size(); ++p) reusable.emplace(pages_[p], page_rows_[p]);
  std::vector<Row> rows; std::vector<const void*> pages; std::vector<std::size_t> page_rows;
  bool changed = full;
  if (tracker) {
    rows.reserve(tracker->points.size());
    std::size_t at{};
    for (std::size_t p = 0; p < tracker->points.page_count(); ++p) {
      const auto size = tracker->points.page_size(p);
      pages.push_back(tracker->points.page_identity(p)); page_rows.push_back(rows.size());
      if (const auto found = reusable.find(pages.back()); found != reusable.end()) {
        rows.insert(rows.end(), rows_.begin() + std::ptrdiff_t(found->second), rows_.begin() + std::ptrdiff_t(found->second + size));
        at += size; continue;
      }
      changed = true;
      for (std::size_t i = 0; i < size; ++i, ++at) {
        const auto& point = tracker->points[at];
        Row row{point.id, QString::fromStdString(point.name), point.enabled, point.locked};
        row.manual = point.anchors.size() > 1; row.surface = point.is_surface(); row.automatic = point.automatic;
        if (tracker->solve)
          if (const auto* solved = core::solved_track(*tracker->solve, point.id)) {
            row.landmark = std::int8_t(solved->state);
            if (solved->state == core::SolvedTrackState::landmark || solved->state == core::SolvedTrackState::direction) row.solve_error = solved->error;
          }
        if (point.samples) {
          // Counts under the Enabled rule, memoized per track (a page rebuild decodes nothing again).
          const auto& facts = editor_.tracking.track_facts(*tracker, point);
          const auto& summary = facts.summary;
          const bool changed = validity == int(core::TrackingValidity::outdated) || validity == int(core::TrackingValidity::invalid);
          row.status = changed ? Status::changed : summary.lost() ? Status::lost : facts.older ? Status::older : Status::tracked;
          row.older = facts.older > facts.older_masks + facts.older_lens ? 0 : facts.older_masks ? 1 : facts.older_lens ? 2 : 0;
          row.error = summary.mean_error;
          if (summary.valid && fps > 0) {
            const auto number = [&](std::int64_t pts) {
              return int(std::llround((double(pts) - double(tracker->frames->origin_pts)) * tracker->frames->time_base_num /
                  tracker->frames->time_base_den * fps));
            };
            row.first = number(summary.first_valid); row.last = number(summary.last_valid);
          }
        }
        rows.push_back(std::move(row));
      }
    }
  }
  changed = changed || pages.size() != pages_.size();
  tracker_ = tracker_id; frames_ = frames; fps_ = fps; validity_ = validity; exclusion_ = std::move(exclusion); inputs_ = inputs;
  solve_ = solve; solve_high_ = tracker && tracker->solve ? core::camera_solve_high_error(*tracker->solve) : 0;
  pages_ = std::move(pages); page_rows_ = std::move(page_rows);
  if (!changed) {
    // Only transient job membership and the sampled Enabled may have changed.
    refresh_animated(tracker_id);
    if (!view_.empty())
      emit dataChanged(index(0, enabled_column), index(int(view_.size()) - 1, status_column),
          {Qt::DisplayRole, Qt::DecorationRole, Qt::CheckStateRole, Qt::ForegroundRole, kKeyStateRole});
    return;
  }
  beginResetModel();
  rows_ = std::move(rows);
  record_of_.clear(); record_of_.reserve(rows_.size());
  for (int i = 0; i < int(rows_.size()); ++i) record_of_.emplace(rows_[std::size_t(i)].id, i);
  animated_.clear();
  refresh_animated(tracker_id);
  rebuild_view();
  endResetModel();
}
bool TrackingListModel::refresh_animated(core::Uuid tracker_id) {
  const auto& document = editor_.session.document();
  // Rows animated before take their base value again (their animation may be gone).
  const auto* authored = document.motion_tracking.find(tracker_id);
  // Rows are in record order: a row's record is found by its index (constant time).
  const auto record_at = [](const core::MotionTrackerIntent* tracker, std::size_t index, core::Uuid id) -> const core::PointTrackIntent* {
    if (!tracker) return nullptr;
    if (index < tracker->points.size() && tracker->points[index].id == id) return &tracker->points[index];
    return tracker->points.find(id);
  };
  bool changed{};
  for (const auto row : animated_) {
    auto& value = rows_[std::size_t(row)];
    const auto* point = record_at(authored, std::size_t(row), value.id);
    const bool base = !point || point->enabled;
    changed = changed || value.enabled != base || value.key != KeyState::none;
    value.enabled = base; value.key = KeyState::none;
  }
  animated_.clear();
  if (!authored) return changed;
  // One scan of the tracker's animation tracks; tracks without Enabled keys cost nothing.
  const auto* sampled = editor_.session.displayed_document().motion_tracking.find(tracker_id);
  const double frame = editor_.timeline.current_frame();
  const auto visit = [&](const core::AnimationTrack& track) {
    if (track.owner != tracker_id || track.keys.empty() || !track.property.starts_with(core::kTrackingTrackPrefix)) return;
    const auto channel = core::tracking_channel_of_address(track.property);
    if (!channel || channel->second != core::TrackingChannel::enabled) return;
    const auto record = record_of_.find(channel->first);
    if (record == record_of_.end()) return;
    auto& row = rows_[std::size_t(record->second)];
    const auto* point = record_at(sampled, std::size_t(record->second), row.id);
    const bool keyed = std::ranges::any_of(track.keys, [&](const core::AnimationKey& key) { return std::abs(key.frame - frame) < 1e-6; });
    const auto key = !track.enabled ? KeyState::disabled : keyed ? KeyState::current : KeyState::between;
    const bool enabled = point ? point->enabled : row.enabled;
    changed = changed || row.enabled != enabled || row.key != key;
    row.enabled = enabled; row.key = key;
    animated_.push_back(record->second);
  };
  const auto& tracks = document.base_animation_tracks();
  if (const auto positions = document.animation_track_positions(tracker_id)) { for (const auto at : *positions) visit(tracks[at]); }
  else for (const auto& track : tracks) visit(track);
  return changed;
}
TrackingListModel::Status TrackingListModel::effective_status(const Row& row) const {
  const auto& progress = editor_.tracking.progress();
  if (progress.running && progress.tracker == tracker_ && progress.lanes.contains(row.id)) return Status::pending;
  return row.enabled ? row.status : Status::excluded;
}
void TrackingListModel::rebuild_view() {
  const auto began = std::chrono::steady_clock::now();
  view_.clear(); view_.reserve(rows_.size());
  for (int i = 0; i < int(rows_.size()); ++i) {
    const auto& row = rows_[std::size_t(i)];
    const bool keep = filter_ == Filter::all || (filter_ == Filter::lost && row.status == Status::lost) ||
        (filter_ == Filter::high_error && row.status != Status::not_tracked && row.error > core::kTrackingHighError) ||
        (filter_ == Filter::manual && row.manual) || (filter_ == Filter::points && !row.surface) || (filter_ == Filter::surfaces && row.surface) ||
        (filter_ == Filter::selected && editor_.tracking.track_selected(tracker_, row.id)) ||
        (filter_ == Filter::erratic && row.landmark == std::int8_t(core::SolvedTrackState::erratic)) ||
        (filter_ == Filter::high_solve_error && row.solve_error > solve_high_);
    if (keep) view_.push_back(i);
  }
  const auto filtered = std::chrono::steady_clock::now();
  filter_ms_ = std::chrono::duration<double, std::milli>(filtered - began).count();
  if (sort_column_ >= 0) {
    const auto kind = [](const Row& row) { return row.surface ? 2 : row.automatic ? 1 : 0; }; // manual, automatic, surface
    const auto less = [&](int a, int b) {
      const auto& x = rows_[std::size_t(a)]; const auto& y = rows_[std::size_t(b)];
      switch (sort_column_) {
        case enabled_column: return x.enabled < y.enabled;
        case lock_column: return x.locked < y.locked;
        case type_column: return kind(x) < kind(y);
        case name_column: return natural_compare(x.name, y.name) < 0;
        case status_column: return x.status < y.status;
        case frames_column: return x.first != y.first ? x.first < y.first : x.last < y.last;
        case solve_error_column: return x.solve_error < y.solve_error;
        case landmark_column: return x.landmark < y.landmark;
        default: return x.error < y.error;
      }
    };
    if (sort_order_ == Qt::AscendingOrder) std::ranges::stable_sort(view_, less);
    else std::ranges::stable_sort(view_, [&](int a, int b) { return less(b, a); });
  }
  view_row_.assign(rows_.size(), -1);
  for (int row = 0; row < int(view_.size()); ++row) view_row_[std::size_t(view_[std::size_t(row)])] = row;
  sort_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - filtered).count();
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  if (profile) std::fprintf(stderr, "tracking list: %zu rows, %zu shown, filter %.3f ms, sort %.3f ms\n", rows_.size(), view_.size(), filter_ms_, sort_ms_);
}
void TrackingListModel::set_filter(Filter filter) {
  if (filter == filter_ && filter != Filter::selected) return;
  beginResetModel(); filter_ = filter; rebuild_view(); endResetModel();
}
void TrackingListModel::sort(int column, Qt::SortOrder order) {
  beginResetModel(); sort_column_ = column; sort_order_ = order; rebuild_view(); endResetModel();
}
core::Uuid TrackingListModel::id_at(int row) const {
  return row >= 0 && row < int(view_.size()) ? rows_[std::size_t(view_[std::size_t(row)])].id : core::Uuid{};
}
TrackingListModel::Status TrackingListModel::status_at(int row) const {
  return row >= 0 && row < int(view_.size()) ? effective_status(rows_[std::size_t(view_[std::size_t(row)])]) : Status::not_tracked;
}
std::optional<int> TrackingListModel::row_of(core::Uuid id) const {
  const auto record = record_of_.find(id);
  if (record == record_of_.end() || view_row_[std::size_t(record->second)] < 0) return std::nullopt;
  return view_row_[std::size_t(record->second)];
}
std::vector<core::Uuid> TrackingListModel::visible_selection() const {
  std::vector<core::Uuid> ids;
  for (const auto row : view_) if (editor_.tracking.track_selected(tracker_, rows_[std::size_t(row)].id)) ids.push_back(rows_[std::size_t(row)].id);
  return ids;
}
int TrackingListModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(view_.size()); }
int TrackingListModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : column_count; }
QVariant TrackingListModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() >= int(view_.size())) return {};
  const auto& row = rows_[std::size_t(view_[std::size_t(index.row())])];
  const auto status = effective_status(row);
  // Colors follow the palette the list paints with (live theme switches included).
  const auto palette = palette_source_ ? palette_source_->palette() : product_palette();
  if (role == Qt::ForegroundRole && !row.enabled) return palette.color(QPalette::Disabled, QPalette::Text);
  switch (index.column()) {
    case enabled_column:
      if (role == Qt::CheckStateRole) return row.enabled ? Qt::Checked : Qt::Unchecked;
      if (role == kKeyStateRole) return int(row.key);
      if (role == Qt::ToolTipRole) {
        static const std::array<QString, 4> keys{QString(), QStringLiteral(" · animated"), QStringLiteral(" · key on this frame"),
            QStringLiteral(" · animation track disabled")};
        return attribute_tooltip(QStringLiteral("tracking.list.enabled")) + keys[std::size_t(row.key)];
      }
      if (role == Qt::AccessibleTextRole) return row.enabled ? QStringLiteral("Enabled") : QStringLiteral("Disabled");
      break;
    case lock_column:
      // The shared icon tint follows the theme from its dark-theme reference color.
      if (role == Qt::DecorationRole && row.locked) return ui_icon(u"lock", {14, 14});
      if (role == Qt::ToolTipRole) return attribute_tooltip(QStringLiteral("tracking.list.locked"));
      if (role == Qt::AccessibleTextRole) return row.locked ? QStringLiteral("Locked") : QStringLiteral("Unlocked");
      break;
    case type_column:
      if (role == Qt::DecorationRole)
        return ui_icon(row.surface ? QStringView(u"square-dashed") : row.automatic ? QStringView(u"sparkles") : QStringView(u"crosshair"), {14, 14});
      if (role == Qt::ToolTipRole)
        return attribute_tooltip(QStringLiteral("tracking.list.type")) + (row.surface ? QStringLiteral(" · Surface track") :
            row.automatic ? QStringLiteral(" · Automatic track (Camera Track)") : QStringLiteral(" · Manual track"));
      if (role == Qt::AccessibleTextRole)
        return row.surface ? QStringLiteral("Surface track") : row.automatic ? QStringLiteral("Automatic point track") : QStringLiteral("Manual point track");
      break;
    case name_column:
      if (role == Qt::DisplayRole || role == Qt::EditRole) return row.name;
      break;
    case status_column:
      if (role == Qt::DisplayRole)
        return status == Status::older && row.older ? (row.older == 1 ? QStringLiteral("Older than mask edit") : QStringLiteral("Older than lens edit"))
                                                    : status_text(status);
      if (role == Qt::DecorationRole) return status_icon(status, palette.color(QPalette::Active, QPalette::Base));
      break;
    case frames_column:
      if (role == Qt::DisplayRole) return row.first < 0 ? QStringLiteral("—") : QStringLiteral("%1–%2").arg(row.first).arg(row.last);
      if (role == Qt::TextAlignmentRole) return int(Qt::AlignRight | Qt::AlignVCenter);
      break;
    case error_column:
      if (role == Qt::DisplayRole) return row.status == Status::not_tracked ? QStringLiteral("—") : QString::number(row.error, 'f', 3);
      if (role == Qt::TextAlignmentRole) return int(Qt::AlignRight | Qt::AlignVCenter);
      break;
    case solve_error_column:
      if (role == Qt::DisplayRole) return row.solve_error < 0 ? QStringLiteral("—") : QString::number(row.solve_error, 'f', 2);
      if (role == Qt::TextAlignmentRole) return int(Qt::AlignRight | Qt::AlignVCenter);
      // Above the solve's high-error threshold: the loss hue (as the point cloud colours it).
      if (role == Qt::ForegroundRole && row.solve_error > solve_high_) return status_color(Status::lost, palette.color(QPalette::Active, QPalette::Base));
      break;
    case landmark_column:
      if (role == Qt::DisplayRole) {
        static const std::array<QString, 5> states{QStringLiteral("Landmark"), QStringLiteral("Direction"), QStringLiteral("Rejected"),
            QStringLiteral("Erratic"), QStringLiteral("Unused")};
        return row.landmark < 0 || row.landmark >= std::int8_t(states.size()) ? QStringLiteral("—") : states[std::size_t(row.landmark)];
      }
      break;
    default: break;
  }
  return {};
}
bool TrackingListModel::setData(const QModelIndex& index, const QVariant& value, int role) {
  if (!index.isValid()) return false;
  const auto id = id_at(index.row());
  core::ActionResult result{true, {}};
  if (index.column() == enabled_column && role == Qt::CheckStateRole) {
    // Same set as the context menu and Space: a checkbox inside the selection applies to
    // the visible selected rows; any other checkbox to its own row.
    auto ids = editor_.tracking.track_selected(tracker_, id) ? visible_selection() : std::vector<core::Uuid>{id};
    result = editor_.tracking.set_enabled(tracker_, ids, value.toInt() == Qt::Checked);
  } else if (index.column() == name_column && role == Qt::EditRole) {
    const auto name = value.toString().trimmed();
    if (name.isEmpty()) return false;
    result = editor_.tracking.rename(tracker_, {id}, name.toStdString());
  } else return false;
  if (!result.ok && failed) failed(QString::fromStdString(result.message));
  // Rebuild after the editor has committed; never reset the model inside setData.
  if (result.ok && edited) QMetaObject::invokeMethod(this, [this] { if (edited) edited(); }, Qt::QueuedConnection);
  return result.ok;
}
Qt::ItemFlags TrackingListModel::flags(const QModelIndex& index) const {
  if (!index.isValid()) return Qt::NoItemFlags;
  auto flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemNeverHasChildren | Qt::ItemIsDragEnabled;
  if (index.column() == enabled_column) flags |= Qt::ItemIsUserCheckable;
  if (index.column() == name_column) flags |= Qt::ItemIsEditable;
  return flags;
}
QStringList TrackingListModel::mimeTypes() const { return {QString::fromUtf8(kOwnerTagMime)}; }
QMimeData* TrackingListModel::mimeData(const QModelIndexList& indexes) const {
  // Every dragged row (the selection), in list order; the first names the track for pickers.
  std::vector<int> rows;
  for (const auto& index : indexes)
    if (index.isValid() && std::ranges::find(rows, index.row()) == rows.end()) rows.push_back(index.row());
  std::ranges::sort(rows);
  QStringList tracks;
  for (const auto row : rows)
    if (const auto track = id_at(row); !track.empty()) tracks.push_back(QString::fromStdString(track.text()));
  if (tracks.isEmpty()) return nullptr;
  auto* mime = new QMimeData;
  mime->setData(QString::fromUtf8(kOwnerTagMime), (tracks.join(QLatin1Char(',')) + QStringLiteral("\ntrack\n") +
                                                  QString::fromStdString(editor_.session.document().id().text())).toUtf8());
  return mime;
}
QVariant TrackingListModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal) return {};
  static const std::array<QString, column_count> titles{QString(), QString(), QString(), QStringLiteral("Name"), QStringLiteral("Status"),
      QStringLiteral("Frames"), QStringLiteral("Match error"), QStringLiteral("Solve error"), QStringLiteral("Landmark")};
  static const std::array<QString, column_count> tips{QStringLiteral("tracking.list.enabled"), QStringLiteral("tracking.list.locked"),
      QStringLiteral("tracking.list.type"), QStringLiteral("tracking.list.name"), QStringLiteral("tracking.list.status"),
      QStringLiteral("tracking.list.frames"), QStringLiteral("tracking.list.error"), QStringLiteral("tracking.list.solve-error"),
      QStringLiteral("tracking.list.landmark")};
  if (role == Qt::DisplayRole) return titles[std::size_t(section)];
  if (role == Qt::ToolTipRole) return attribute_tooltip(tips[std::size_t(section)]);
  if (role == Qt::AccessibleTextRole && section == enabled_column) return QStringLiteral("Enabled");
  if (role == Qt::AccessibleTextRole && section == lock_column) return QStringLiteral("Locked");
  if (role == Qt::DecorationRole && section == lock_column) return ui_icon(u"lock", {12, 12});
  if (role == Qt::AccessibleTextRole && section == type_column) return QStringLiteral("Type");
  if (role == Qt::DecorationRole && section == type_column) return ui_icon(u"shapes", {12, 12});
  return {};
}
} // namespace vecto::ui::windows
