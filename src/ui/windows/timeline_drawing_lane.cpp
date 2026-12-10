#include "timeline_drawing_lane.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "timeline_visibility_table.hpp"
#include "ui_theme_colors.hpp"
#include "drawing_cel_label.hpp"
#include "attribute_tooltips.hpp"
#include "timeline_tween_marks.hpp"
#include "ui_icons.hpp"

#include <QtCore/QSettings>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QCursor>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QHelpEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolTip>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {
constexpr std::array<int, 3> kRowHeights{28, 48, 68};  // Small, Medium, Large
constexpr double kRadius = 5.0;
// Cel bars fill the row above the slim visibility strip the table draws below.
constexpr double kEdgeGrip = 5.0;
}  // namespace

int& drawing_row_size() {
  static int size = std::clamp(QSettings().value(QStringLiteral("timeline/drawingRowSize"), 1).toInt(), 0, 2);
  return size;
}

namespace {
// The smallest thumbnail bucket covering `device` pixels of height.
}  // namespace

TimelineDrawingLane::TimelineDrawingLane(core::EditorServices& editor, TimelineVisibilityTable& table,
                                         std::function<void(core::ActionResult)> command,
                                         std::function<void()> relayout)
    : QObject(&table), editor_(editor), table_(table), command_(std::move(command)), relayout_(std::move(relayout)),
      thumbnails_(editor, this),
      waveform_(editor, [this](double x) { return table_.frameAt(x); }) {
  thumbnails_.updated = [this] {
    table_.viewport()->update();
    preview_.refresh();
  };
  waveform_.updated = [this] { table_.viewport()->update(); };
}

TimelineDrawingLane::~TimelineDrawingLane() = default;

void TimelineDrawingLane::prune_waveforms() {
  waveform_.prune();
}

QRectF TimelineDrawingLane::bar_rect(QRectF row) const { return row.adjusted(0, 3, 0, view_ == 0 ? -13 : -3); }

int TimelineDrawingLane::row_height(const core::Uuid& owner) const {
  return drawing_layer(editor_.session.document(), owner) || waveform_.audio_source(owner)
      ? (view_ == 2 ? 28 : kRowHeights[std::size_t(drawing_row_size())]) : 0;
}

void TimelineDrawingLane::paint(QPainter& painter, const core::Uuid& owner, QRectF row) {
  const auto* layer = drawing_layer(editor_.session.document(), owner);
  if (!layer) {
    if (waveform_.audio_source(owner)) {
      painter.save();
      painter.setClipRect(row, Qt::IntersectClip);
      waveform_.paint(painter, owner, bar_rect(row), theme_color(QColor(QStringLiteral("#5b8fc0"))));
      painter.restore();
    }
    return;
  }
  // Exposures as they play: composed where a clip plays them, the source's in Edit Source.
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), owner);
  const auto& mouth = sheet.mouth_chart;
  const auto& exposures = sheet.exposures;
  const auto current = core::exposed_drawing(sheet, editor_.timeline.current_edit_frame());
  const double dpr = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
  painter.save();
  painter.setClipRect(row);
  painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
  painter.setPen(Qt::NoPen);
  QFont font = painter.font();
  font.setPixelSize(10);
  font.setBold(true);
  painter.setFont(font);
  const QRectF bars = bar_rect(row);
  const bool thumbs = view_ != 2 && drawing_row_size() > 0;
  // Timing keeps authored tween spans visible even without a selection.
  if (view_ == 2) for (std::size_t index = 0; index < exposures.size(); ++index) {
    if (!exposures[index].tween) continue;
    auto tint = theme_color(QColor(core::drawing_tween_live(sheet, index)
        ? QStringLiteral("#527ca8") : QStringLiteral("#e0605a")));
    tint.setAlpha(45);
    QPainterPath span;
    span.addRoundedRect(span_rect(owner, index), kRadius, kRadius);
    painter.fillPath(span, tint);
  }
  std::vector<std::pair<std::int32_t, QPainterPath>> selected_cells;
  for (const auto& exposure : exposures) {
    const double left = table_.frameX(exposure.start), right = table_.frameX(exposure.end);
    if (table_.frameX(core::drawing_tween_end(sheet, std::size_t(&exposure - exposures.data()))) < row.left() || left > row.right()) continue;
    const QRectF rect(left + 1, bars.top(), std::max(2.0, right - left - 2), bars.height());
    const double radius = std::min(kRadius, std::min(rect.width(), rect.height()) / 2);
    QPainterPath cell;
    cell.addRoundedRect(rect, radius, radius);
    if (exposure.drawing.text().empty()) {  // explicit blank: a faint empty cell
      painter.fillPath(cell, QColor(255, 255, 255, 14));
      selected_cells.push_back({exposure.start, cell});
      continue;
    }
    const bool shown = exposure.drawing == current;
    painter.fillPath(cell, neutral_theme_color(shown ? QColor(QStringLiteral("#4a4d54")) : QColor(QStringLiteral("#303237"))));
    if (view_ == 2 && exposure.tween) {
      auto tint = theme_color(QColor(core::drawing_tween_live(sheet, std::size_t(&exposure - exposures.data()))
          ? QStringLiteral("#527ca8") : QStringLiteral("#e0605a")));
      tint.setAlpha(45); painter.fillPath(cell, tint);
    }
    selected_cells.push_back({exposure.start, cell});
    // The thumbnail keeps its aspect at the cell height, cropped to the rounded cell.
    if (thumbs && rect.width() >= 12) {
      const auto pixmap = thumbnails_.thumbnail(exposure.drawing, DrawingThumbnails::bucket(rect.height() * dpr));
      if (!pixmap.isNull()) {
        // Centred: the drawing sits in the middle of its thumbnail.
        const double width = rect.height() * pixmap.width() / std::max(1, pixmap.height());
        painter.save();
        painter.setClipPath(cell, Qt::IntersectClip);
        painter.setOpacity(shown ? 1.0 : 0.85);
        painter.drawPixmap(QRectF(rect.center().x() - width / 2, rect.top(), width, rect.height()), pixmap, pixmap.rect());
        painter.restore();
      }
    }
    // A role shows as a coloured stripe along the bar and a letter after the number.
    const auto role = core::drawing_role(sheet, exposure.drawing);
    if (role != core::DrawingRole::none) {
      static constexpr std::array<const char*, core::kDrawingRoleCount> colors{"", "#ef6a5a", "#5aa2ef", "#9aa0a6", "#b98af0"};
      painter.save();
      painter.setClipPath(cell, Qt::IntersectClip);
      painter.fillRect(QRectF(rect.left(), rect.bottom() - 3, rect.width(), 3), QColor(QString::fromLatin1(colors[std::size_t(role)])));
      painter.restore();
    }
    if (view_ != 2 && rect.width() >= 14) {
      const auto label = drawing_cel_label(*layer, exposure.drawing, rect.width() >= 24, rect.width() >= 30);
      const double tag_height = std::min(14.0, rect.height() - 4);
      const QRectF tag(rect.left() + 3, rect.top() + 2, std::min(rect.width() - 6, 8.0 + 6.0 * label.size()), tag_height);
      QPainterPath pill;
      const qreal tag_radius = ui_corner_radius(3, table_.viewport());
      pill.addRoundedRect(tag, tag_radius, tag_radius);
      painter.fillPath(pill, QColor(0, 0, 0, 220));
      painter.setPen(Qt::white);
      painter.drawText(tag, Qt::AlignCenter, label);
      painter.setPen(Qt::NoPen);
    }
    if (view_ == 2) {
      painter.setPen(Qt::NoPen); painter.setBrush(theme_color(QColor(QStringLiteral("#c9cdd3"))));
      painter.drawEllipse(QPointF(rect.left() + std::min(10.0, rect.width() / 2), rect.center().y()), 2.5, 2.5);
      painter.setBrush(Qt::NoBrush);
    }
    // A drawing exposed more than once (held or reused) carries an accent dot.
    if (rect.width() >= 20 && std::ranges::count(exposures, exposure.drawing, &core::DrawingExposure::drawing) > 1) {
      painter.setBrush(QColor(QStringLiteral("#e2b46f")));
      painter.drawEllipse(QPointF(rect.right() - 6, rect.top() + 6), 2.5, 2.5);
      painter.setBrush(Qt::NoBrush);
    }
    if (exposure.tween && (view_ != 2 || std::ranges::find(editor_.timeline.timeline_selection().exposures,
        core::DrawingExposureRef{owner, exposure.start}) != editor_.timeline.timeline_selection().exposures.end())) {
      paint_tween_span(painter, sheet, std::size_t(&exposure - exposures.data()),
                       span_rect(owner, std::size_t(&exposure - exposures.data())),
                       [this](double frame) { return table_.frameX(frame); }, false, &editor_.session.document());
    }
  }
  painter.setBrush(Qt::NoBrush);
  for (std::size_t index = 0; index + 1 < exposures.size(); ++index) {
    const auto gap = gap_rect(owner, index);
    if (gap.isEmpty() || !gap.intersects(row)) continue;
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#727780"))), 1));
    if (view_ == 2 && std::ranges::find(editor_.timeline.timeline_selection().exposures, core::DrawingExposureRef{owner, exposures[index].start}) !=
        editor_.timeline.timeline_selection().exposures.end()) {
      auto color = theme_color(QColor(QStringLiteral("#527ca8"))); color.setAlpha(60);
      painter.setBrush(color);
    }
    painter.drawRoundedRect(gap, kRadius, kRadius);
    painter.setBrush(Qt::NoBrush);
    if (exposures[index].tween && !exposures[index].tween->easing_source.text().empty())
      painter.drawPixmap(gap.center() - QPointF(7, 7), ui_icon_pixmap(u"link", {14, 14},
          theme_color(QColor(QStringLiteral("#bfc1ba"))).name().toLatin1(), dpr));
  }
  // The dialogue under the number tags, so mouths line up with syllables.
  if (mouth && !mouth->dialogue.text().empty())
    waveform_.paint(painter, mouth->dialogue, bars.height() > 30 ? bars.adjusted(0, 17, 0, 0) : bars,
                    theme_color(QColor(120, 165, 205, 200)));
  // Selected exposures carry the selected-key outline.
  const auto& selection = marquee_ ? *marquee_ : editor_.timeline.timeline_selection().exposures;
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor(QStringLiteral("#fff4ea")), 2));
  for (const auto& [start, cell] : selected_cells)
    if (std::ranges::find(selection, core::DrawingExposureRef{owner, start}) != selection.end()) painter.drawPath(cell);
  painter.setPen(Qt::NoPen);
  // Moves stream through the shared key gesture; an edge drag previews each new hold.
  if (drag_ && drag_->started && drag_->edge) {
    for (const auto& e : exposures) {
      if (std::ranges::find(selection, core::DrawingExposureRef{owner, e.start}) == selection.end()) continue;
      const double end = std::max<double>(e.start + 1, e.end + drag_->delta);
      QPainterPath preview;
      preview.addRoundedRect(QRectF(table_.frameX(e.start) + 1, bars.top(), table_.frameX(end) - table_.frameX(e.start) - 2,
                                    bars.height()), kRadius, kRadius);
      painter.fillPath(preview, QColor(255, 255, 255, 56));
    }
  }
  // Where a clip plays the layer's drawings its cells are read-only and dimmed toward the lane;
  // Edit Source shows the source's own cells instead.
  if (!core::drawing_sheet_edits_source(editor_.session.document(), owner)) {
    auto dim = neutral_theme_color(QColor(QStringLiteral("#1b1d21")));
    dim.setAlpha(150);
    for (const auto& [start, end] : core::animation_clip_sheet_spans(editor_.session.document(), owner)) {
      const double left = std::max(row.left(), table_.frameX(start));
      const double right = std::min(row.right(), table_.frameX(end));
      if (right > left) painter.fillRect(QRectF(left, bars.top(), right - left, bars.height()), dim);
    }
  }
  // An undo or drag can remove the seam under a still pointer.
  const bool seam = seam_ && seam_->layer == owner && core::drawing_hold_seam(sheet, seam_->frame);
  if (seam && !drag_) {
    const auto button = seam_button(*seam_);
    QPainterPath face;
    const qreal button_radius = ui_corner_radius(4, table_.viewport());
    face.addRoundedRect(button, button_radius, button_radius);
    painter.fillPath(face, neutral_theme_color(QColor(QStringLiteral("#15191C"))));
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#dfb58e"))), 1));
    painter.drawPath(face);
    painter.drawPixmap(button.adjusted(2, 2, -2, -2).topLeft(),
        ui_icon_pixmap(u"fold-horizontal", QSize(8, 8), theme_color(QColor(QStringLiteral("#dfb58e"))).name().toLatin1(), dpr));
  }
  painter.restore();
}

std::optional<TimelineDrawingLane::Seam> TimelineDrawingLane::seam_at(QPointF point) const {
  const auto target = hit(point);
  if (!target) return std::nullopt;
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), target->layer);
  for (const auto& exposure : sheet.exposures)
    if (std::abs(point.x() - table_.frameX(exposure.start)) <= 10 && core::drawing_hold_seam(sheet, exposure.start))
      return Seam{target->layer, exposure.start};
  return std::nullopt;
}

QRectF TimelineDrawingLane::seam_button(const Seam& seam) const {
  for (std::size_t row = 0; row < table_.rows().size(); ++row)
    if (table_.rows()[row].owner == seam.layer && !table_.rows()[row].track) {
      const auto bars = bar_rect(QRectF(0, table_.rowViewportPosition(int(row)), 1, table_.rowHeight(int(row))));
      // Straddling the bars' top edge, so the lower part of the seam keeps the resize grip.
      return {table_.frameX(seam.frame) - 6, bars.top() - 2, 12, 12};
    }
  return {};
}

QRectF TimelineDrawingLane::span_rect(const core::Uuid& layer, std::size_t index) const {
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), layer);
  for (std::size_t row = 0; row < table_.rows().size(); ++row)
    if (table_.rows()[row].owner == layer && !table_.rows()[row].track) {
      const auto bars = bar_rect(QRectF(0, table_.rowViewportPosition(int(row)), 1, table_.rowHeight(int(row))));
      const double left = table_.frameX(sheet.exposures[index].start), right = table_.frameX(core::drawing_tween_end(sheet, index));
      return {left + 1, bars.top(), std::max(2.0, right - left - 2), bars.height()};
    }
  return {};
}

QRectF TimelineDrawingLane::gap_rect(const core::Uuid& layer, std::size_t index) const {
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), layer);
  if (index + 1 >= sheet.exposures.size()) return {};
  const auto& a = sheet.exposures[index];
  const auto& b = sheet.exposures[index + 1];
  if (a.end >= b.start || a.drawing.text().empty() || b.drawing.text().empty()) return {};
  auto rect = span_rect(layer, index);
  rect.setLeft(table_.frameX(a.end) + 1);
  rect.setRight(table_.frameX(b.start) - 1);
  return rect;
}

std::optional<std::size_t> TimelineDrawingLane::gap_at(const Hit& target) const {
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), target.layer);
  for (std::size_t index = 0; index + 1 < sheet.exposures.size(); ++index)
    if (target.frame >= sheet.exposures[index].end && target.frame < sheet.exposures[index + 1].start &&
        !gap_rect(target.layer, index).isEmpty()) return index;
  return std::nullopt;
}

void TimelineDrawingLane::gap_menu(const Hit& target, std::size_t index, QPoint global) {
  const auto exposure = core::drawing_sheet_for_edit(editor_.session.document(), target.layer)->exposures[index];
  const core::DrawingExposureRef ref{target.layer, exposure.start};
  const bool has_tween = exposure.tween.has_value();
  if (has_tween && std::ranges::find(editor_.timeline.timeline_selection().exposures, ref) == editor_.timeline.timeline_selection().exposures.end())
    command_(editor_.drawing_layers.select_drawing_exposure(ref));
  QMenu menu(&table_);
  menu.setToolTipsVisible(true);
  auto* create = menu.addAction(QStringLiteral("Create Tween"), [this, ref] {
    command_(editor_.drawing_layers.create_drawing_tween(ref.layer, ref.start));
  });
  create->setEnabled(!has_tween);
  create->setToolTip(attribute_tooltip(QStringLiteral("timeline.tween.create")));
  auto* remove = menu.addAction(QStringLiteral("Remove Tween"), [this] {
    command_(editor_.drawing_layers.remove_drawing_tweens());
  });
  remove->setEnabled(has_tween);
  remove->setToolTip(attribute_tooltip(QStringLiteral("timeline.tween.remove")));
  menu.addSeparator();
  populate_tween_menu(menu, ref);
  menu.exec(global);
}

void TimelineDrawingLane::populate_tween_menu(QMenu& menu, const core::DrawingExposureRef& clicked) {
  auto targets = editor_.timeline.timeline_selection().exposures;
  std::erase_if(targets, [&](const auto& ref) {
    const auto sheet = core::drawing_sheet_for_edit(editor_.session.document(), ref.layer);
    const auto at = sheet ? core::drawing_exposure_at(*sheet, ref.start) : std::nullopt;
    return !at || !sheet->exposures[*at].tween;
  });
  const auto add = [&](const char* label, const char* help, auto callback, bool enabled) {
    auto* action = menu.addAction(QString::fromLatin1(label), this, callback);
    action->setToolTip(attribute_tooltip(QString::fromLatin1(help))); action->setEnabled(enabled);
  };
  add("Copy Tween", "timeline.tween.copy", [this, targets, clicked] {
    command_(editor_.drawing_layers.copy_drawing_tween(targets.empty() ? clicked : targets.front()));
  }, targets.size() == 1);
  add("Paste Tween", "timeline.tween.paste", [this, targets] {
    command_(editor_.drawing_layers.paste_drawing_tweens(targets));
  }, !targets.empty() && editor_.drawing_layers.has_tween_clipboard());
  add("Link Tween...", "timeline.tween.link", [this, targets] {
    link_targets_ = targets;
    table_.setFocus(Qt::ShortcutFocusReason);
    table_.viewport()->setCursor(Qt::CrossCursor);
    QToolTip::showText(table_.viewport()->mapToGlobal(QPoint(16, 16)), attribute_tooltip(QStringLiteral("timeline.tween.pick")), table_.viewport());
  }, !targets.empty());
  add("Unlink Tween", "timeline.tween.unlink", [this, targets] {
    command_(editor_.drawing_layers.link_drawing_tweens(targets, std::nullopt));
  }, !targets.empty());
}

std::optional<std::size_t> TimelineDrawingLane::tween_span(const Hit& target) const {
  return core::drawing_tween_span_at(*core::drawing_sheet_for_edit(editor_.session.document(), target.layer), target.frame);
}

std::optional<TweenHandle> TimelineDrawingLane::tween_handle(const Hit& target, QPointF point) const {
  const auto index = tween_span(target);
  if (view_ == 2 && index && std::ranges::find(editor_.timeline.timeline_selection().exposures,
      core::DrawingExposureRef{target.layer, core::drawing_sheet_for_edit(editor_.session.document(), target.layer)->exposures[*index].start}) ==
      editor_.timeline.timeline_selection().exposures.end()) return std::nullopt;
  return index ? tween_handle_at(*core::drawing_sheet_for_edit(editor_.session.document(), target.layer), *index,
                                 span_rect(target.layer, *index), [this](double frame) { return table_.frameX(frame); }, false, point, &editor_.session.document())
               : std::nullopt;
}

std::optional<TimelineDrawingLane::Hit> TimelineDrawingLane::hit(QPointF point) const {
  const int row = table_.rowAt(int(point.y()));
  if (row < 0 || std::size_t(row) >= table_.rows().size() || table_.rows()[std::size_t(row)].track) return std::nullopt;
  const auto owner = table_.rows()[std::size_t(row)].owner;
  const auto* layer = drawing_layer(editor_.session.document(), owner);
  if (!layer) return std::nullopt;
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), owner);
  // Below the bars, the visibility strip keeps its own gestures.
  const QRectF bars = bar_rect(QRectF(0, table_.rowViewportPosition(row), 1, table_.rowHeight(row)));
  if (point.y() < bars.top() - 2 || point.y() > bars.bottom() + 1) return std::nullopt;
  Hit result{owner, std::nullopt, table_.frameAt(point.x())};
  if (const auto index = core::drawing_exposure_at(sheet, result.frame)) {
    result.exposure = sheet.exposures[*index];
    result.edge = std::abs(point.x() - table_.frameX(result.exposure->end)) <= kEdgeGrip;
  } else if (const auto previous = core::drawing_exposure_at(sheet, result.frame - 0.5)) {
    // The right-edge grip extends a few pixels past the bar's end.
    const auto& exposure = sheet.exposures[*previous];
    if (std::abs(point.x() - table_.frameX(exposure.end)) <= kEdgeGrip) { result.exposure = exposure; result.edge = true; }
  }
  return result;
}

// Moves to the clicked frame and selects the clicked drawing, so the Object
// Manager shows it. A selection already inside that drawing (e.g. its colour
// sublayer) is kept, as is the layer for a blank or gap.
void TimelineDrawingLane::jump(double frame) {
  // In Edit Source the lane shows the clip's own frames; the scene playhead goes where that frame plays.
  const auto target = editor_.timeline.scene_frame_for_edit(std::int32_t(std::floor(frame)));
  if (target != editor_.timeline.current_frame()) command_(editor_.timeline.set_current_frame(target));
}

void TimelineDrawingLane::focus_cel(const core::Uuid& layer, const core::Uuid& drawing, double frame) {
  jump(frame);
  const auto& document = editor_.session.document();
  const auto within = [&](const core::Uuid& root) {
    const auto primary = editor_.session.selection().primary;
    for (auto cursor = primary; cursor; cursor = document.parent_of(*cursor))
      if (*cursor == root) return true;
    return false;
  };
  const auto& owner = drawing.text().empty() ? layer : drawing;
  if (!within(owner) || (drawing.text().empty() && editor_.session.selection().primary != layer)) command_(editor_.session.set_selection(owner));
}

bool TimelineDrawingLane::open_gap_tween_bar(QPointF point) {
  const auto target = hit(point);
  if (!target || !gap_at(*target)) return false;
  if (const auto span = tween_span(*target)) {
    const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), target->layer);
    command_(editor_.drawing_layers.select_drawing_exposure({target->layer, sheet.exposures[*span].start}));
  }
  jump(target->frame);
  editor_.drawing_layers.open_tween_bar(target->layer);
  command_({true, {}});
  table_.viewport()->update();
  return true;
}

bool TimelineDrawingLane::viewport_event(QEvent* event) {
  if (!link_targets_.empty() && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    link_targets_.clear(); table_.viewport()->unsetCursor(); return true;
  }
  if (ease_drag_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    ease_drag_.reset();
    if (editor_.session.transaction_active()) command_(editor_.session.cancel_transaction());
    return true;
  }
  if (event->type() == QEvent::ToolTip) {
    const auto* help = static_cast<QHelpEvent*>(event);
    const auto target = hit(QPointF(help->pos()));
    if (!target) return false;
    if (const auto gap = gap_at(*target); gap && !tween_handle(*target, QPointF(help->pos())) && gap_rect(target->layer, *gap).contains(help->pos())) {
      QToolTip::showText(help->globalPos(), attribute_tooltip(QStringLiteral("timeline.tween.gap")), table_.viewport());
      return true;
    }
    if (!tween_span(*target)) return false;
    const auto handle = tween_handle(*target, QPointF(help->pos()));
    const auto id = handle ? (handle->ease_in ? QStringLiteral("timeline.tween.ease_in") : QStringLiteral("timeline.tween.ease_out"))
                           : QStringLiteral("timeline.tween.span");
    QToolTip::showText(help->globalPos(), attribute_tooltip(id), table_.viewport());
    return true;
  }
  if (ease_drag_ && (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease)) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const auto sheet = core::drawing_sheet_for_edit(editor_.session.document(), ease_drag_->layer);
    const auto index = sheet ? core::drawing_exposure_at(*sheet, ease_drag_->start) : std::nullopt;
    if (index) {
      const auto ease = tween_handle_ease(*sheet, *index,
          [this](double frame) { return table_.frameX(frame); }, ease_drag_->ease_in, false, mouse->position());
      command_(editor_.drawing_layers.set_drawing_tweens({{ease_drag_->layer, ease_drag_->start}},
          ease_drag_->ease_in ? std::nullopt : std::optional{ease}, ease_drag_->ease_in ? std::optional{ease} : std::nullopt,
          std::nullopt));
    }
    if (event->type() == QEvent::MouseButtonRelease) {
      ease_drag_.reset();
      if (editor_.session.transaction_active()) command_(editor_.session.commit_transaction());
    }
    table_.viewport()->update();
    return true;
  }
  if (!drag_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape &&
      editor_.drawing_layers.tween_bar_layer()) {
    editor_.drawing_layers.close_tween_bar();
    command_({true, {}});
    return true;
  }
  if (drag_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    const bool streaming = drag_->started && !drag_->edge;
    drag_.reset(); table_.viewport()->unsetCursor(); table_.viewport()->update();
    if (streaming && editor_.session.transaction_active()) command_(editor_.session.cancel_transaction());
    return true;
  }
  // Right-click on a cel: the Drawing menu replaces the keys' context menu.
  if (event->type() == QEvent::ContextMenu) {
    const auto* request = static_cast<QContextMenuEvent*>(event);
    const auto target = hit(QPointF(request->pos()));
    if (!target) return false;
    if (const auto gap = view_ == 2 ? tween_span(*target) : gap_at(*target)) {
      hide_preview();
      gap_menu(*target, *gap, request->globalPos());
      return true;
    }
    hide_preview();
    // Inside an already selected Drawing Layer the menu keeps the object selection
    // (e.g. drawings picked for Expose Selected Drawings) and only jumps there.
    const auto layers = editor_.drawing_layers.selected_drawing_layers();
    if (std::ranges::find(layers, target->layer) != layers.end()) jump(target->frame);
    else focus_cel(target->layer, target->exposure ? target->exposure->drawing : core::Uuid{}, target->frame);
    if (target->exposure) {
      const core::DrawingExposureRef ref{target->layer, target->exposure->start};
      if (std::ranges::find(editor_.timeline.timeline_selection().exposures, ref) == editor_.timeline.timeline_selection().exposures.end())
        command_(editor_.drawing_layers.select_drawing_exposure(ref));
    }
    QMenu menu(&table_);
    populate_menu(menu);
    if (auto* drawing = menu.findChild<QMenu*>(QStringLiteral("timelineDrawingMenu"))) drawing->exec(request->globalPos());
    event->accept();
    return true;
  }
  if (event->type() == QEvent::Leave) {
    hide_preview();
    if (std::exchange(seam_, std::nullopt)) table_.viewport()->update();
    if (std::exchange(cursor_owned_, false)) table_.viewport()->unsetCursor();
    return false;
  }
  if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
      event->type() != QEvent::MouseButtonRelease) return false;
  const auto* mouse = static_cast<QMouseEvent*>(event);
  const auto point = mouse->position();
  if (!link_targets_.empty() && event->type() == QEvent::MouseMove) {
    table_.viewport()->setCursor(Qt::CrossCursor); return true;
  }
  if (drag_) {
    if (event->type() == QEvent::MouseMove) {
      if (!drag_->started && (point - drag_->press).manhattanLength() >= QApplication::startDragDistance()) {
        // A move drags the whole timeline selection (exposures and keys) as one gesture.
        if (!drag_->edge) {
          const auto result = editor_.timeline.begin_key_transaction(drag_->copy ? "Reuse Drawings" : "Move Exposures");
          if (!result.ok) { drag_.reset(); command_(result); return true; }
        }
        drag_->started = true;
      }
      if (!drag_->started) return true;
      drag_->copy = mouse->modifiers().testFlag(Qt::AltModifier);
      drag_->delta = std::int32_t(std::lround(table_.frameAt(point.x()) - drag_->press_frame));
      if (!drag_->edge) command_(editor_.timeline.stream_selected_key_transform(drag_->delta, 0, drag_->copy));
      table_.viewport()->update();
      return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
      const auto drag = *drag_;
      drag_.reset();
      table_.viewport()->unsetCursor();
      if (!drag.started) {
        // A plain click narrows a multiple selection to the clicked exposure and
        // focuses its cel; Shift keeps the object selection (and its rows).
        if (!drag.modifiers.testFlag(Qt::ShiftModifier)) {
          command_(editor_.drawing_layers.select_drawing_exposure({drag.layer, drag.exposure.start}));
          focus_cel(drag.layer, drag.exposure.drawing, drag.press_frame);
        }
      } else if (!drag.edge) command_(editor_.session.commit_transaction());
      else command_(editor_.drawing_layers.resize_selected_exposures(drag.delta));
      table_.viewport()->update();
      return true;
    }
    return true;
  }
  if (event->type() == QEvent::MouseMove && mouse->buttons() == Qt::NoButton) {
    if (const auto seam = seam_at(point); seam.has_value() != seam_.has_value() ||
        (seam && (seam->layer != seam_->layer || seam->frame != seam_->frame))) {
      seam_ = seam;
      table_.viewport()->update();
    }
    if (seam_ && seam_button(*seam_).contains(point)) {
      hide_preview();
      table_.viewport()->setCursor(Qt::PointingHandCursor);
      cursor_owned_ = true;
      return true;
    }
    const auto target = hit(point);
    hover(point);
    if (!target) {
      if (std::exchange(cursor_owned_, false)) table_.viewport()->unsetCursor();
      return false;
    }
    // Owning the bar area keeps the strip's hover from replacing this cursor.
    table_.viewport()->setCursor(target->edge ? Qt::SizeHorCursor : Qt::ArrowCursor);
    cursor_owned_ = true;
    return true;
  }
  if (event->type() != QEvent::MouseButtonPress) return false;
  seam_ = seam_at(point);
  if (seam_ && mouse->button() == Qt::LeftButton && seam_button(*seam_).contains(point)) {
    const auto seam = *std::exchange(seam_, std::nullopt);
    command_(editor_.drawing_layers.merge_drawing_holds(seam.layer, seam.frame));
    return true;
  }
  const auto target = hit(point);
  if (!target) return false;
  hide_preview();
  if (mouse->button() == Qt::RightButton) return true;  // the ContextMenu event opens the Drawing menu
  if (mouse->button() != Qt::LeftButton) return true;
  const auto modifiers = mouse->modifiers();
  if (!link_targets_.empty()) {
    if (const auto span = tween_span(*target)) {
      const auto e = core::drawing_sheet_for_edit(editor_.session.document(), target->layer)->exposures[*span];
      const auto targets = std::exchange(link_targets_, {});
      table_.viewport()->unsetCursor();
      command_(editor_.drawing_layers.link_drawing_tweens(targets, core::DrawingExposureRef{target->layer, e.start}));
    }
    return true;
  }
  if (view_ == 2) {
    if (const auto span = tween_span(*target); span && !tween_handle(*target, point)) {
      const auto e = core::drawing_sheet_for_edit(editor_.session.document(), target->layer)->exposures[*span];
      command_(editor_.drawing_layers.select_drawing_exposure({target->layer, e.start},
          modifiers.testFlag(Qt::ControlModifier) ? core::SelectionGesture::toggle :
          modifiers.testFlag(Qt::ShiftModifier) ? core::SelectionGesture::add : core::SelectionGesture::replace));
      editor_.drawing_layers.open_tween_bar(target->layer);
      command_({true, {}});
      return true;
    }
  }
  if (const auto span = tween_span(*target); span && !modifiers) {
    // An ease handle drags its amount; an in-between inside a cel opens the Tween
    // bar there and never joins the selection used for time moves.
    if (const auto handle = tween_handle(*target, point)) {
      if (!core::drawing_sheet_for_edit(editor_.session.document(), target->layer)->exposures[*span].tween->easing_source.text().empty()) return true;
      const auto opened = editor_.session.begin_artboard_transaction(handle->ease_in ? "Tween Ease In" : "Tween Ease Out");
      if (!opened.ok) { command_(opened); return true; }
      ease_drag_ = EaseDrag{target->layer, handle->start, handle->ease_in};
      return true;
    }
    if (!target->exposure || gap_at(*target)) return false;
    if (std::floor(target->frame) > core::drawing_sheet_for_edit(editor_.session.document(), target->layer)->exposures[*span].start) {
      command_(editor_.drawing_layers.select_drawing_exposure({target->layer, core::drawing_sheet_for_edit(editor_.session.document(), target->layer)->exposures[*span].start}));
      jump(target->frame);
      editor_.drawing_layers.open_tween_bar(target->layer);
      command_({true, {}});
      table_.viewport()->update();
      return true;
    }
  }
  // Empty gap space passes through to marquee selection; only ease handles intercept it.
  if (!target->exposure || gap_at(*target)) return false;
  const core::DrawingExposureRef ref{target->layer, target->exposure->start};
  const auto& selected = editor_.timeline.timeline_selection().exposures;
  const bool was_selected = std::ranges::find(selected, ref) != selected.end();
  if (modifiers.testFlag(Qt::ControlModifier)) {
    command_(editor_.drawing_layers.select_drawing_exposure(ref, core::SelectionGesture::toggle));
    table_.viewport()->update();
    return true;
  }
  if (modifiers.testFlag(Qt::ShiftModifier)) command_(editor_.drawing_layers.select_drawing_exposure(ref, core::SelectionGesture::add));
  else if (!was_selected) command_(editor_.drawing_layers.select_drawing_exposure(ref));
  drag_ = Drag{target->layer, *target->exposure, point, target->frame, target->edge,
               modifiers.testFlag(Qt::AltModifier), false, modifiers};
  if (target->edge) table_.viewport()->setCursor(Qt::SizeHorCursor);
  table_.viewport()->update();
  return true;
}

std::vector<core::DrawingExposureRef> TimelineDrawingLane::exposures_in(QRectF rect) const {
  std::vector<core::DrawingExposureRef> result;
  const double first = table_.frameAt(rect.left()), last = table_.frameAt(rect.right());
  for (int row = 0; row < int(table_.rows().size()); ++row) {
    const auto& data = table_.rows()[std::size_t(row)];
    if (data.track || table_.isRowHidden(row)) continue;
    const auto* layer = drawing_layer(editor_.session.document(), data.owner);
    if (!layer) continue;
    const QRectF bars = bar_rect(QRectF(0, table_.rowViewportPosition(row), 1, table_.rowHeight(row)));
    if (bars.bottom() < rect.top() || bars.top() > rect.bottom()) continue;
    const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), data.owner);
    for (const auto& exposure : sheet.exposures)
      if ((view_ == 2 && exposure.tween ? core::drawing_tween_end(sheet, std::size_t(&exposure - sheet.exposures.data())) : exposure.end) > first && exposure.start <= last) result.push_back({data.owner, exposure.start});
  }
  return result;
}

void TimelineDrawingLane::set_marquee_preview(std::optional<std::vector<core::DrawingExposureRef>> preview) {
  marquee_ = std::move(preview);
  table_.viewport()->update();
}

void TimelineDrawingLane::hover(QPointF point) {
  const auto target = hit(point);
  if (view_ == 2 || !target || !target->exposure || target->exposure->drawing.text().empty() || drawing_row_size() == 0) {
    hide_preview();
    return;
  }
  preview_.show(target->exposure->drawing, table_.viewport()->mapToGlobal(point.toPoint()));
}

void TimelineDrawingLane::hide_preview() { preview_.hide(); }

}  // namespace vecto::ui::windows
