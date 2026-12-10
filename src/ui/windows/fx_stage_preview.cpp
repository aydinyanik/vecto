#include "fx_stage_preview.hpp"
#include "product_canvas.hpp"
#include "hierarchy_tree.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "ui_theme.hpp"
#include "hotkey_preferences.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "../../renderer/skia_fx_stage_preview.hpp"
#include "../system_cursor.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolTip>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QHelpEvent>
#include <QtGui/QTabletEvent>
#include <QtCore/QTimer>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
bool same(const core::FxBranchSource& a, const core::FxBranchSource& b) {
  return a.owner == b.owner && a.definition == b.definition && a.group == b.group;
}
QRect badge_rect(const QRect& row, const QModelIndex& index) {
  const auto x = hierarchy_control_x(kHierarchyNameLeft, index.data(kHierarchyDepthRole).toInt());
  return {x - hierarchy_px(30), row.center().y() - hierarchy_px(11), hierarchy_px(22), hierarchy_px(22)};
}
}
FxStagePreview::FxStagePreview(ProductCanvas& canvas, HierarchyTree& tree, core::EditorServices& editor)
    : QObject(&canvas), canvas_(canvas), tree_(&tree), editor_(editor) {
  session_ = editor_.session.document_session_generation();
  tree.viewport()->installEventFilter(this);
  canvas.installEventFilter(this);
  qApp->installEventFilter(this);
  if (auto* delegate = dynamic_cast<HierarchyItemDelegate*>(tree.itemDelegate()))
    delegate->fx_preview_badge = [this](const QModelIndex& row) { return badge(row); };
  // A plain child of the WA_PaintOnScreen canvas would become an opaque native
  // subsurface over the swapchain. Like the canvas notices, the controls are a
  // translucent frameless window: Wayland places a tooltip-type window as an
  // xdg_popup relative to the canvas window, where a Tool window would be
  // placed by the compositor.
  const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
  pill_ = new QWidget(&canvas, (wayland ? Qt::ToolTip : Qt::Tool) | Qt::FramelessWindowHint |
                                   Qt::WindowDoesNotAcceptFocus);
  pill_->setAttribute(Qt::WA_TranslucentBackground);
  pill_->setAttribute(Qt::WA_ShowWithoutActivating);
  pill_->setAttribute(Qt::WA_StyledBackground);
  pill_->setObjectName("fxStagePreviewControls");
  pill_->setStyleSheet(neutral_theme_style(QStringLiteral(
      "QWidget#fxStagePreviewControls{background:#282B27;border:1px solid #4D514B;border-radius:8px;}"
      "QToolButton{padding:3px 8px;min-width:0;min-height:22px;}")));
  auto* row = new QHBoxLayout(pill_); row->setContentsMargins(6, 4, 6, 4); row->setSpacing(3);
  label_ = new QLabel(QStringLiteral("Preview A"), pill_); row->addWidget(label_);
  const auto button = [&](const char* text, const char* help, std::function<void()> action) {
    auto* value = new QToolButton(pill_); value->setText(QString::fromUtf8(text));
    value->setFocusPolicy(Qt::NoFocus);  // Canvas shortcuts and Escape keep working.
    value->setObjectName(QString::fromLatin1(help));
    value->setAccessibleName(QString::fromLatin1(help).mid(14)); bind_attribute_help(value, QString::fromLatin1(help));
    connect(value, &QToolButton::clicked, this, std::move(action)); row->addWidget(value); return value;
  };
  const auto view = [this](int mode) { mode_ = mode; layout_controls(); canvas_.submit_scene(); };
  show_a_ = button("A", "FxStagePreviewA", [view] { view(0); });
  wipe_ = button("Wipe", "FxStagePreviewWipe", [view] { view(1); });
  difference_ = button("Difference", "FxStagePreviewDifference", [this, view] {
    // Clicking the active Difference switches between absolute and signed.
    if (mode_ == 3 || mode_ == 4) signed_difference_ = !signed_difference_;
    view(signed_difference_ ? 4 : 3);
  });
  show_b_ = button("B", "FxStagePreviewB", [view] { view(2); });
  for (auto* value : {show_a_, wipe_, difference_, show_b_}) value->setCheckable(true);
  swap_ = button("⇄", "FxStagePreviewSwap", [this] {
    std::swap(a_, b_);
    std::swap(a_input_, b_input_);
    apply();
  });
  // A single previewed stage can be compared with what it receives.
  compare_input_ = button("Compare Input", "FxStagePreviewCompareInput", [this] {
    if (!a_ || b_) return;
    b_ = *a_;
    b_->id = core::make_uuid_v7();
    b_input_ = true;
    apply();
  });
  button("×", "FxStagePreviewExit", [this] { clear(); });
  pill_->hide();
}
FxStagePreview::~FxStagePreview() {
  if (tree_) if (auto* delegate = dynamic_cast<HierarchyItemDelegate*>(tree_->itemDelegate()))
    delegate->fx_preview_badge = {};
}
std::optional<core::FxBranchSource> FxStagePreview::endpoint(const QModelIndex& row) const {
  if (row.data(Qt::UserRole + 1).toString() != QStringLiteral("appearance-effect")) return {};
  auto owner = row.parent();
  while (owner.isValid() && !owner.data(kHierarchyStyledRole).toBool()) owner = owner.parent();
  if (!owner.isValid()) return {};
  core::FxBranchSource source{{}, core::Uuid{owner.data(Qt::UserRole).toString().toStdString()},
      core::Uuid{row.data(Qt::UserRole + 2).toString().toStdString()},
      core::Uuid{row.data(Qt::UserRole).toString().toStdString()}};
  return core::valid_fx_branch_source(editor_.session.document(), source) ? std::optional{source} : std::nullopt;
}
QString FxStagePreview::badge(const QModelIndex& row) const {
  const auto source = endpoint(row);
  if (source && a_ && same(*source, *a_)) return QStringLiteral("A");
  if (source && b_ && same(*source, *b_)) return QStringLiteral("B");
  return QStringLiteral("fx");
}
void FxStagePreview::activate(core::FxBranchSource source, bool control, const QModelIndex& clicked) {
  if (a_ && control) {
    if (!same(source, *a_)) { source.id = core::make_uuid_v7(); b_ = source; b_input_ = false; }
  } else if (a_ && same(source, *a_)) { clear(); return; }
  else {
    const bool was_active = a_.has_value();
    source.id = core::make_uuid_v7(); a_ = source; b_.reset();
    a_input_ = false; b_input_ = false;
    // The two-selection shortcut only starts a preview. A plain click while active always clears B.
    if (!was_active && tree_) {
      const auto rows = tree_->selectedRowsInOrder();
      if (rows.size() == 2 && rows.contains(clicked))
        for (const auto& row : rows) if (auto other = endpoint(row); other && !same(*other, source)) {
          other->id = core::make_uuid_v7(); b_ = *other; b_input_ = false;
        }
    }
  }
  apply();
}
void FxStagePreview::apply() {
  std::vector<core::FxStagePreviewSource> sources;
  if (a_) sources.push_back({*a_, a_input_});
  if (b_) sources.push_back({*b_, b_input_});
  const auto result = editor_.evaluation.set_fx_stage_preview(std::move(sources));
  if (!result.ok) {
    a_.reset(); b_.reset(); a_input_ = false; b_input_ = false;
    (void)editor_.evaluation.set_fx_stage_preview({});
  }
  session_ = editor_.session.document_session_generation();
  layout_controls(); if (tree_) tree_->viewport()->update(); canvas_.submit_scene();
}
void FxStagePreview::clear() {
  drag_part_ = DividerPart::none;
  a_.reset(); b_.reset(); a_input_ = false; b_input_ = false;
  apply();
}
void FxStagePreview::layout_controls() {
  if (!wipe_visible()) { drag_part_ = DividerPart::none; set_divider_hover(DividerPart::none); }
  const bool shown = a_.has_value() && canvas_.isVisible() && !canvas_.window()->isMinimized() &&
      !application_inactive_;
  // Controls reflect the state even while hidden, so they are right when shown again.
  const bool pair = b_.has_value();
  label_->setVisible(!pair);
  for (auto* value : {show_a_, wipe_, difference_, show_b_, swap_}) value->setVisible(pair);
  compare_input_->setVisible(!pair);
  show_a_->setText(a_input_ ? QStringLiteral("Input") : QStringLiteral("A"));
  show_b_->setText(b_input_ ? QStringLiteral("Input") : QStringLiteral("B"));
  show_a_->setChecked(mode_ == 0); wipe_->setChecked(mode_ == 1); show_b_->setChecked(mode_ == 2);
  difference_->setChecked(mode_ == 3 || mode_ == 4);
  difference_->setText(signed_difference_ ? QStringLiteral("Signed") : QStringLiteral("Difference"));
  if (!shown) { pill_->hide(); return; }
  pill_->adjustSize();
  pill_->move(canvas_.mapToGlobal(QPoint((canvas_.width() - pill_->width()) / 2,
                                         canvas_.height() - pill_->height() - 12)));
  pill_->show();
}
bool FxStagePreview::flip_key(QKeyEvent& event) {
  const auto type = event.type();
  if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress) return false;
  if (!a_ || !b_ || !canvas_.isVisible() || !hotkeys().matches(QStringLiteral("FxStagePreviewFlip"), event))
    return false;
  // Accept the override too, so neither a tool nor a panel's type-search takes
  // the key; each physical press flips once, ignoring auto-repeat.
  event.accept();
  if (type == QEvent::KeyPress && !event.isAutoRepeat()) {
    mode_ = mode_ == 0 ? 2 : 0;
    layout_controls();
    canvas_.submit_scene();
  }
  return true;
}
bool FxStagePreview::wipe_visible() const {
  return a_ && b_ && mode_ == 1 && canvas_.isVisible();
}
QPointF FxStagePreview::view_point(core::Point normalized) const {
  return {normalized.x * canvas_.width(), normalized.y * canvas_.height()};
}
FxStagePreview::DividerPart FxStagePreview::divider_part(QPointF view) const {
  if (!wipe_visible()) return DividerPart::none;
  const auto start = view_point(wipe_start_);
  const auto end = view_point(wipe_end_);
  // Handles take priority over the line they sit on; grab margins suit a pen.
  const auto distance = [](QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); };
  constexpr double handle_reach = 11.0;
  constexpr double line_reach = 6.0;
  const double start_distance = distance(view, start);
  const double end_distance = distance(view, end);
  if (std::min(start_distance, end_distance) <= handle_reach)
    return start_distance <= end_distance ? DividerPart::start : DividerPart::end;
  const auto direction = end - start;
  const double length = std::hypot(direction.x(), direction.y());
  if (length <= 0.0) return DividerPart::none;
  const auto offset = view - start;
  const double across = std::abs(direction.x() * offset.y() - direction.y() * offset.x()) / length;
  return across <= line_reach ? DividerPart::line : DividerPart::none;
}
void FxStagePreview::drag_divider(QPointF view) {
  const double width = std::max(1, canvas_.width());
  const double height = std::max(1, canvas_.height());
  // Handles stay fully on the canvas so they can always be grabbed again.
  constexpr double margin = 8.0;
  const auto normalized = [&](QPointF point) { return core::Point{point.x() / width, point.y() / height}; };
  const auto start = view_point(drag_start_);
  const auto end = view_point(drag_end_);
  if (drag_part_ == DividerPart::line) {
    auto direction = end - start;
    const double length = std::hypot(direction.x(), direction.y());
    if (length <= 0.0) return;
    direction /= length;
    // Move across the line only, so the handles keep their places along it.
    const QPointF normal{-direction.y(), direction.x()};
    const auto pointer = view - drag_origin_;
    double shift = pointer.x() * normal.x() + pointer.y() * normal.y();
    double low = -1e9;
    double high = 1e9;
    for (const auto point : {start, end}) {
      const auto bound = [&](double value, double axis, double extent) {
        if (std::abs(axis) < 1e-6) return;
        auto first = (margin - value) / axis;
        auto second = (extent - margin - value) / axis;
        if (first > second) std::swap(first, second);
        low = std::max(low, first);
        high = std::min(high, second);
      };
      bound(point.x(), normal.x(), width);
      bound(point.y(), normal.y(), height);
    }
    if (low <= high) shift = std::clamp(shift, low, high);
    wipe_start_ = normalized(start + normal * shift);
    wipe_end_ = normalized(end + normal * shift);
  } else {
    // A handle follows the pointer and the other handle is the pivot.
    const QPointF moved{std::clamp(view.x(), margin, std::max(margin, width - margin)),
                        std::clamp(view.y(), margin, std::max(margin, height - margin))};
    const auto pivot = drag_part_ == DividerPart::start ? end : start;
    if (std::hypot(moved.x() - pivot.x(), moved.y() - pivot.y()) < 24.0) return;
    (drag_part_ == DividerPart::start ? wipe_start_ : wipe_end_) = normalized(moved);
  }
  canvas_.submit_scene();
}
void FxStagePreview::set_divider_hover(DividerPart part) {
  if (part == hover_part_) return;
  if (hover_part_ == DividerPart::none) {
    canvas_had_cursor_ = canvas_.testAttribute(Qt::WA_SetCursor);
    canvas_cursor_ = canvas_.cursor();
  }
  hover_part_ = part;
  if (part == DividerPart::none) {
    if (canvas_had_cursor_) canvas_.setCursor(canvas_cursor_);
    else canvas_.unsetCursor();
    return;
  }
  if (part != DividerPart::line) {
    canvas_.setCursor(ui::system_cursor(canvas_.cursor_for_handle(TransformHandle::rotate)));
    return;
  }
  const auto direction = view_point(wipe_end_) - view_point(wipe_start_);
  const bool upright = std::abs(direction.y()) >= std::abs(direction.x());
  canvas_.setCursor(ui::system_cursor(upright ? Qt::SplitHCursor : Qt::SplitVCursor));
}
bool FxStagePreview::divider_event(QEvent& event) {
  const auto type = event.type();
  const bool press = type == QEvent::TabletPress || type == QEvent::MouseButtonPress ||
      type == QEvent::MouseButtonDblClick;
  const bool move = type == QEvent::TabletMove || type == QEvent::MouseMove;
  const bool release = type == QEvent::TabletRelease || type == QEvent::MouseButtonRelease;
  const bool dragging = drag_part_ != DividerPart::none;
  if (type == QEvent::Leave && !dragging) { set_divider_hover(DividerPart::none); return false; }
  if (type == QEvent::ToolTip) {
    const auto& help = static_cast<QHelpEvent&>(event);
    const auto part = divider_part(help.pos());
    if (part == DividerPart::none) return false;
    const auto id = part == DividerPart::line ? QStringLiteral("FxStagePreviewWipe")
                                              : QStringLiteral("FxStagePreviewWipeRotate");
    QToolTip::showText(help.globalPos(), attribute_tooltip(id), &canvas_);
    return true;
  }
  if (!press && !move && !release) return false;
  // Tablet events are accepted here, so Qt synthesizes no mouse events for the
  // same pen contact and no canvas tool starts underneath the divider.
  const auto& pointer = static_cast<QSinglePointEvent&>(event);
  const bool held = pointer.buttons().testFlag(Qt::LeftButton);
  if (dragging) {
    drag_divider(pointer.position());
    // A Wayland surface transition can deliver the pen release without its
    // button bit; any release or buttonless mouse move with the tip up ends the drag.
    if ((release && !held) || (type == QEvent::MouseMove && !held)) {
      drag_part_ = DividerPart::none;
      set_divider_hover(divider_part(pointer.position()));
    }
    event.accept();
    return true;
  }
  const auto part = divider_part(pointer.position());
  if (press && part != DividerPart::none && pointer.button() == Qt::LeftButton) {
    drag_part_ = part;
    drag_origin_ = pointer.position();
    drag_start_ = wipe_start_;
    drag_end_ = wipe_end_;
    set_divider_hover(part);
    event.accept();
    return true;
  }
  // Only hover owns the divider: a canvas gesture crossing it keeps its moves.
  if (move && pointer.buttons() == Qt::NoButton) {
    set_divider_hover(part);
    // Keep the canvas's hover cursor logic from replacing the divider cursor.
    if (part != DividerPart::none) { event.accept(); return true; }
  }
  return false;
}
void FxStagePreview::prepare(std::optional<renderer::CanvasOverlay>& overlay) {
  if (updating_) return;
  if (a_ && (session_ != editor_.session.document_session_generation() ||
      !core::valid_fx_branch_source(editor_.session.document(), *a_) ||
      (b_ && !core::valid_fx_branch_source(editor_.session.document(), *b_)))) {
    // Avoid re-entering submission while adopting a document or a deleted endpoint.
    a_.reset(); b_.reset(); layout_controls();
    QTimer::singleShot(0, this, [this] { updating_ = true; clear(); updating_ = false; });
    return;
  }
  // Controls follow state changes and canvas geometry events, not every submitted frame.
  if (!a_) return;
  if (!overlay) overlay.emplace();
  const auto& scene = editor_.frame.scene();
  std::shared_ptr<const core::EvaluatedScene> first, second;
  // Each activation has its own id; A and its Input share the same endpoint.
  for (const auto& [request, captured] : scene.fx_stage_previews) {
    if (request.stage.id == a_->id && request.input == a_input_) first = captured;
    if (b_ && request.stage.id == b_->id && request.input == b_input_) second = captured;
  }
  if (!first) return;
  const auto names = QString::fromStdString(core::fx_branch_source_name(editor_.session.document(), *a_));
  label_->setToolTip(names);
  overlay->preview = renderer::make_fx_stage_preview(std::move(first), std::move(second),
      scene.artboard_bounds, canvas_.project_view().camera, *overlay, mode_,
      renderer::FxStageWipe{wipe_start_, wipe_end_});
}
bool FxStagePreview::eventFilter(QObject* watched, QEvent* event) {
  if (a_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && widget->window() == canvas_.window() && !QApplication::activePopupWidget()) {
      clear(); event->accept(); return true;
    }
  }
  if (watched == qApp && event->type() == QEvent::ApplicationStateChange) {
    // The controls are their own window, which the compositor stacks above
    // other applications. Hide them while another application is active;
    // Vecto's own floating panels and menus keep the application active.
    application_inactive_ = QGuiApplication::applicationState() != Qt::ApplicationActive;
    layout_controls();
  }
  if (watched == &canvas_ && divider_event(*event)) return true;
  if (watched == &canvas_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Hide))
    layout_controls();
  // The controls are their own window: follow moves and minimizing of the canvas's ancestors.
  if (a_ && watched != &canvas_ && watched->isWidgetType() &&
      (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show ||
       event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange) &&
      static_cast<QWidget*>(watched)->isAncestorOf(&canvas_))
    layout_controls();
  if (tree_ && watched == tree_->viewport()) {
    if (event->type() == QEvent::MouseButtonRelease && consumed_) { consumed_ = false; return true; }
    if (event->type() == QEvent::MouseMove && consumed_) return true;
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      const auto row = tree_->indexAt(mouse->position().toPoint());
      if (mouse->button() == Qt::LeftButton && badge_rect(tree_->visualRect(row), row).contains(mouse->position().toPoint()))
        if (auto source = endpoint(row)) {
          consumed_ = true;
          if (event->type() != QEvent::MouseButtonDblClick) activate(*source, mouse->modifiers().testFlag(Qt::ControlModifier), row);
          return true;
        }
    }
    if (event->type() == QEvent::ToolTip) {
      const auto* help = static_cast<QHelpEvent*>(event); const auto row = tree_->indexAt(help->pos());
      if (endpoint(row) && badge_rect(tree_->visualRect(row), row).contains(help->pos())) {
        QToolTip::showText(help->globalPos(), attribute_tooltip(QStringLiteral("FxStagePreviewBadge")), tree_); return true;
      }
    }
  }
  return QObject::eventFilter(watched, event);
}
}
