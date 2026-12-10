#include "vecto/core/constraint_commands.hpp"
#include "../tablet_input.hpp"
#include "hierarchy_tree.hpp"
#include "appearance_rows_list.hpp"
#include "asset_drag_drop.hpp"
#include "material_relationships.hpp"
#include "hierarchy_particle_controls.hpp"
#include "object_manager_flow_preferences.hpp"
#include "filter_layer_reach_bracket.hpp"
#include "hierarchy_fold_state.hpp"
#include "hierarchy_folding.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "swatch_drop.hpp"
#include "drawing_thumbnails.hpp"

namespace vecto::ui::windows {

HierarchyTree::HierarchyTree(core::EditorServices &editor, std::function<void()> changed,
              std::function<void(QString)> failed, QWidget *parent)
  : QTreeView(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  model_ = new HierarchyModel(editor_, this);
  model_->setViewState([this](const QModelIndex& row) { return isExpanded(row); },
                       [this](int row, const QModelIndex& parent) { return isRowHidden(row, parent); });
  setModel(model_);
  fold_state_ = new HierarchyFoldState(*this, *model_, editor_.session);
  bind_hierarchy_flow(*this);
  reach_bracket_ = new FilterLayerReachBracket(*this, editor_);
  setProperty("hierarchyRows", true);
  // Renaming starts only from the slow second click on a name.
  setEditTriggers(QAbstractItemView::NoEditTriggers);
  setSelectionMode(QAbstractItemView::ExtendedSelection);
  setDragEnabled(true);
  setAcceptDrops(true);
  setDropIndicatorShown(true);
  setAutoScroll(true);
  setAutoExpandDelay(650);
  setDefaultDropAction(Qt::MoveAction);
  setRootIsDecorated(false);
  setIndentation(0);
  setHeaderHidden(true);
  setUniformRowHeights(true);
  setMouseTracking(true);
  install_material_relationships(*this,editor_);
  folding_ = new HierarchyFolding(*this, editor_);
  configureStateStrokes();
  connect(verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this] { refreshDropPreview(); });
  auto *delegate = new HierarchyItemDelegate(this);
  auto* thumbnails = new DrawingThumbnails(editor_, this);
  thumbnails->updated = [this] { viewport()->update(); };
  delegate->source_thumbnail = [thumbnails](const QString& source, int device_height) {
    return thumbnails->thumbnail(core::Uuid{source.toStdString()}, DrawingThumbnails::bucket(device_height));
  };
  delegate->thumbnail = [this, thumbnails](const QModelIndex& row, int device_height) {
    const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
    return editor_.session.document().raster.find_paint_layer(id)
        ? thumbnails->thumbnail(id, DrawingThumbnails::bucket(device_height)) : QPixmap{};
  };
  setItemDelegate(delegate);
  connect(delegate, &QAbstractItemDelegate::closeEditor, this,
          [this](QWidget *editor, QAbstractItemDelegate::EndEditHint) {
            if (editing_name_id_.isEmpty()) return;
            const QString id = std::exchange(editing_name_id_, {});
            const auto *line = qobject_cast<QLineEdit *>(editor);
            if (!line || !editor->property("vectoRenameCommitted").toBool()) return;
            const QString name = line->text().trimmed();
            const core::Uuid object_id{id.toStdString()};
            if (name.isEmpty() ||
                name.toStdString() == editor_.session.document().name_of(object_id))
              return;
            const auto* tag = editor_.session.document().appearance.find_style_tag(object_id);
            const auto result = tag && core::audio_fx_definition(editor_.session.document(), object_id)
                ? editor_.images.rename_audio_fx({tag->owner, {}, object_id}, name.toStdString())
                : editor_.hierarchy.rename_object(object_id, name.toStdString());
            QTimer::singleShot(0, this, [this, result] {
              finishControlAction(result);
            });
          });
  const auto expansion_changed = [this] {
    refreshDropPreview();
    viewport()->update();
  };
  connect(this, &QTreeView::expanded, this, [this, expansion_changed](const QModelIndex& row) {
    std::vector<QPersistentModelIndex> shown;
    const auto collect = [&](auto&& self, const QModelIndex& parent) -> void {
      for (int index = 0; index < model_->rowCount(parent); ++index) {
        if (isRowHidden(index, parent)) continue;
        const auto child = model_->index(index, 0, parent);
        shown.emplace_back(child);
        if (isExpanded(child)) self(self, child);
      }
    };
    collect(collect, row);
    growColumn(shown);
    expansion_changed();
  });
  connect(this, &QTreeView::collapsed, this, expansion_changed);
  // Rows whose values changed may need a wider column (more tag badges).
  connect(model_, &QAbstractItemModel::dataChanged, this,
          [this](const QModelIndex& first, const QModelIndex& last) {
            if (!syncing_rows_) return;
            for (int row = first.row(); row <= last.row(); ++row)
              changed_rows_.emplace_back(model_->index(row, 0, first.parent()));
          });
}

void HierarchyTree::growColumn(const std::vector<QPersistentModelIndex>& rows) {
  // Like resizeColumnToContents(0), for the rows that changed: the column
  // only grows, so rows that are never shown are never measured.
  const auto shown = [this](QModelIndex row) {
    for (; row.isValid(); row = row.parent())
      if (isRowHidden(row.row(), row.parent()) || (row.parent().isValid() && !isExpanded(row.parent())))
        return false;
    return true;
  };
  QStyleOptionViewItem option;
  initViewItemOption(&option);
  int width = columnWidth(0);
  for (const auto& row : rows)
    if (row.isValid() && shown(row)) width = std::max(width, itemDelegate()->sizeHint(option, row).width());
  if (width > columnWidth(0)) setColumnWidth(0, width);
}

void HierarchyTree::syncRows(bool preview, bool reveal) {
  const auto changes = changes_.take(editor_);
  if (preview) {
    (void)model_->sync(changes, true);
    viewport()->update();
    return;
  }
  if (fold_state_->beginSync(collapsed_tags_)) publishTagState();
  const int scroll = verticalScrollBar()->value();
  changed_rows_.clear();
  syncing_rows_ = true;
  const auto result = model_->sync(changes);
  syncing_rows_ = false; fold_state_->endSync();
  for (const auto& row : result.created) {
    if (!row.isValid()) continue;
    if (model_->tagRowHidden(row)) setRowHidden(row.row(), row.parent(), true);
    if (fold_state_->initiallyExpanded(row)) setExpanded(row, true);
    // New Nulls under a Motion Tracker (Create Null) stay visible: open the rows above them.
    if (const auto parent = row.parent(); !changes.reset && parent.isValid() && !isExpanded(parent) &&
        editor_.session.document().motion_tracking.find(core::Uuid{parent.data(Qt::UserRole).toString().toStdString()}))
      for (auto above = parent; above.isValid() && !isExpanded(above); above = above.parent()) setExpanded(above, true);
  }
  // A moved row's container owns its visibility; drop the old owner's flag.
  for (const auto& row : result.placed)
    if (row.isValid()) setRowHidden(row.row(), row.parent(), model_->tagRowHidden(row));
  restoreTagState();
  model_->setWarning(editor_.evaluation.evaluation_warning());
  model_->setImageDefects(editor_.evaluation.image_defects());
  // Rows keep their selection; only editor selection or row changes reapply it.
  if (changes.reset || changes.selection || changes.subselection || result.topology || reveal)
    applySelection(changes.reset, reveal);
  if (result.topology) doItemsLayout();
  if (changes.reset) {
    resizeColumnToContents(0);
  } else {
    changed_rows_.insert(changed_rows_.end(), result.created.begin(), result.created.end());
    changed_rows_.insert(changed_rows_.end(), result.placed.begin(), result.placed.end());
    growColumn(changed_rows_);
  }
  changed_rows_.clear();
  verticalScrollBar()->setValue(scroll);
  viewport()->update();
}

QModelIndex HierarchyTree::rowIndex(const QString& id) const {
  if (const auto row = model_->rowIndex(core::Uuid{id.toStdString()}); row.isValid()) return row;
  const auto find = [&](auto&& self, const QModelIndex& parent) -> QModelIndex {
    for (int index = 0; index < model_->rowCount(parent); ++index) {
      const auto row = model_->index(index, 0, parent);
      if (row.data(Qt::UserRole).toString() == id) return row;
      if (const auto found = self(self, row); found.isValid()) return found;
    }
    return {};
  };
  return find(find, {});
}

bool HierarchyTree::stateStrokeActive() const { return state_stroke_.has_value(); }

void HierarchyTree::cancelStateStroke() { finishStateStroke(false); }

bool HierarchyTree::event(QEvent* event) {
  if (state_stroke_ && (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide))
    finishStateStroke(false);
  return QTreeView::event(event);
}

bool HierarchyTree::viewportEvent(QEvent* event) {
  if (state_stroke_ && event->type() == QEvent::UngrabMouse) finishStateStroke(false);
  return QTreeView::viewportEvent(event);
}

void HierarchyTree::mouseMoveEvent(QMouseEvent* event) {
  if (chip_press_row_.isValid() && event->buttons().testFlag(Qt::LeftButton)) {
    if ((event->position().toPoint() - drag_press_position_).manhattanLength() >= QApplication::startDragDistance())
      dragMaskChip();
    event->accept(); return;
  }
  // A tag chip press drags the tag, also on an unselected object row.
  if (consumed_tag_press_ && !pending_tag_id_.isEmpty() && event->buttons().testFlag(Qt::LeftButton)) {
    if ((event->position().toPoint() - tag_press_position_).manhattanLength() >= QApplication::startDragDistance())
      beginTagDrag();
    event->accept(); return;
  }
  if (kept_press_row_.isValid() && event->buttons().testFlag(Qt::LeftButton)) {
    if ((event->position().toPoint() - kept_press_position_).manhattanLength() >= QApplication::startDragDistance())
      dragKeptRow(std::exchange(kept_press_row_, QPersistentModelIndex{}));
    event->accept(); return;
  }
  if (consumed_tag_press_ && event->buttons().testFlag(Qt::LeftButton)) {
    if (!pending_tag_id_.isEmpty() &&
        (event->position().toPoint() - tag_press_position_).manhattanLength() >= QApplication::startDragDistance())
      beginTagDrag();
    event->accept(); return;
  }
  if (state_stroke_) {
    if (event->buttons().testFlag(Qt::LeftButton)) paintStateRows(event->position().toPoint());
    else finishStateStroke(false);
    event->accept(); return;
  }
  // Selected rows start their drag here too, not only through QAbstractItemView's own
  // threshold, which some platforms never reach while dragging.
  if (state() == DraggingState && event->buttons().testFlag(Qt::LeftButton) &&
      (event->position().toPoint() - drag_press_position_).manhattanLength() >= QApplication::startDragDistance()) {
    setState(NoState);
    startDrag(model()->supportedDragActions());
    event->accept(); return;
  }
  QTreeView::mouseMoveEvent(event);
}

void HierarchyTree::keyboardSearch(const QString&) {}

void HierarchyTree::keyPressEvent(QKeyEvent* event) {
  if (state_stroke_ && event->key() == Qt::Key_Escape) {
    finishStateStroke(false); event->accept(); return;
  }
  if (event->key() == Qt::Key_Delete && deleteFocusedTag()) {
    event->accept();
    return;
  }
  QTreeView::keyPressEvent(event);
}

std::optional<core::Uuid> HierarchyTree::thumbnailAt(QPoint point) const {
  const auto row = indexAt(point);
  if (!row.isValid() || !hierarchy_swatch_rect(visualRect(row), row.data(kHierarchyDepthRole).toInt()).contains(point)) return {};
  const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
  if (!editor_.session.document().object_of(id)) return {};
  return id;
}

void HierarchyTree::mousePressEvent(QMouseEvent *event) {
  drag_finished_ = false;
  // Pressing an unselected object row selects it only on release: dragging it (into an
  // inspector reference slot or onto another row) keeps the current selection.
  kept_press_row_ = QPersistentModelIndex{};
  if (const auto row = indexAt(event->position().toPoint());
      event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier && row.isValid() &&
      row.data(kHierarchyStyledRole).toBool() && !selectionModel()->isSelected(row) &&
      editor_.session.document().object_of(core::Uuid{row.data(Qt::UserRole).toString().toStdString()})) {
    kept_press_row_ = row;
    kept_press_position_ = event->position().toPoint();
  }
  press_keeps_selection_ = kept_press_row_.isValid();
  drag_press_position_ = event->position().toPoint();
  pending_tag_id_.clear();
  consumed_tag_press_ = false;
  pending_blank_selection_ = event->button() == Qt::LeftButton &&
      event->modifiers() == Qt::NoModifier && !indexAt(event->position().toPoint()).isValid();
  if (const bool load = event->button() == Qt::LeftButton && event->modifiers().testFlag(Qt::ControlModifier);
      (load || event->button() == Qt::RightButton) && thumbnailSelectionActive && thumbnailSelectionActive())
    if (const auto id = thumbnailAt(event->position().toPoint())) {
      consumed_tag_press_ = true;  // the release must not select the row either
      press_keeps_selection_ = false;
      pending_blank_selection_ = false;
      if (load && thumbnailSelectionLoad) thumbnailSelectionLoad(*id, event->modifiers());
      event->accept();
      return;
    }
  if (event->button() == Qt::LeftButton) {
    if (const QPersistentModelIndex row = indexAt(event->position().toPoint()); row.isValid()) {
      const QRect tag_row = visualRect(row);
      const bool has_physics = row.data(kHierarchyHasPhysicsRole).toBool();
      const QPoint point = event->position().toPoint();
      if (row.data(Qt::UserRole+1).toString()==QStringLiteral("particle-creation")) {
        const auto labels=row.data(Qt::UserRole+4).toStringList();
        for(int action=0;action<labels.size();++action)
          if(hierarchy_add_button_rect(tag_row,hierarchy_control_x(kHierarchyNameLeft,row.data(kHierarchyDepthRole).toInt()),labels,action,font()).contains(point)) {
            consumed_tag_press_=true;press_keeps_selection_=false;
            activate_particle_row(*this,row,action,editor_,changed_,failed_);event->accept();return;
          }
        event->accept();return;
      }
      if (nodeTagAt(row, point)) { toggleNodeRows(row); setFocus(Qt::MouseFocusReason); event->accept(); return; }
      if (row.data(kHierarchyHasCustomControlsRole).toBool() && hierarchy_custom_controls_rect(tag_row, row).contains(point)) {
        consumed_tag_press_ = true; press_keeps_selection_ = false; rename_candidate_id_.clear();
        focusTagForRow({});
        if (customControlsActivated) customControlsActivated(core::Uuid{row.data(Qt::UserRole).toString().toStdString()});
        event->accept(); return;
      }
      if (pressMaskChip(row, point)) { event->accept(); return; }
      if (toggleTagEnabled(row, point, event->modifiers())) { event->accept(); return; }
      if (activateConstraintTag(row, point, event->modifiers())) { event->accept(); return; }
      if (const auto graph = nodeRowGraph(row); graph && row.parent().isValid()) {
        tag_press_position_ = point; activateGraphTag(row.parent(), *graph, false);
        if (row.isValid()) setCurrentIndex(row);
        event->accept(); return;
      }
      if (has_physics && hierarchy_tag_rect(tag_row, true, true).contains(point)) {
        consumed_tag_press_ = true;
        rename_candidate_id_.clear();
        const core::Uuid owner{row.data(Qt::UserRole).toString().toStdString()};
        tag_press_position_ = point;
        focusTag(row, HierarchyTagFocus::physics);
        (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
        pending_tag_id_ = focused_tag_owner_;
        pending_tag_kind_ = HierarchyTagFocus::physics;
        setFocus(Qt::MouseFocusReason);
        if (physicsTagActivated) physicsTagActivated(owner);
        return;
      }
      if (activateAudioFxBadge(row, point)) { event->accept(); return; }
      if (const auto style = styleTagAt(row, point)) {
        consumed_tag_press_ = true;
        rename_candidate_id_.clear();
        tag_press_position_ = point;
        focusStyle(row, *style);
        (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
        pending_tag_id_ = QString::fromStdString(style->text());
        pending_tag_kind_ = HierarchyTagFocus::fx;
        toggleStyle(row, pending_tag_id_);
        setFocus(Qt::MouseFocusReason);
        (void)editor_.session.select_effect(std::nullopt);
        const core::Uuid owner{focused_tag_owner_.toStdString()};
        if (editor_.session.selection().primary != owner) (void)editor_.session.select(owner, core::SelectionGesture::replace);
        setCurrentIndex(row);
        QTimer::singleShot(0, this, [this] { changed_(); });
        return;
      }
      if (const auto kind = row.data(Qt::UserRole + 1).toString();
          kind.endsWith(QStringLiteral("add-effect")) || kind.endsWith(QStringLiteral("add-step"))) {
        // Leave the tree selection alone; the press opens the catalog like a menu button.
        consumed_tag_press_ = true;
        rename_candidate_id_.clear();
        event->accept();
        emit clicked(row);
        return;
      }
      if (beginStateStroke(row, point)) return;
      const int depth = row.data(kHierarchyDepthRole).toInt();
      const auto hit = [&](int left) {
        return QRect(hierarchy_control_x(left, depth) - hierarchy_px(4), tag_row.top(),
                     hierarchy_px(26), tag_row.height())
            .contains(event->position().toPoint());
      };
      if (model_->rowCount(row) > 0 && hit(kHierarchyDisclosureLeft)) {
        consumed_tag_press_ = true;
        rename_candidate_id_.clear();
        rename_click_timer_.invalidate();
        const bool expanded = !isExpanded(row);
        const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
        const auto& selection = editor_.session.selection().ordered;
        setExpanded(row, expanded);
        if (editor_.session.document().object_of(id) &&
            std::ranges::find(selection, id) != selection.end()) {
          for (const auto& selected : selection) {
            const auto target = model_->rowIndex(selected);
            if (target.isValid() && editor_.session.document().object_of(selected) &&
                model_->rowCount(target) > 0)
              setExpanded(target, expanded);
          }
        }
        event->accept();
        return;
      }
    }
  }
  QTreeView::mousePressEvent(event);
  if (pending_blank_selection_) {
    rename_candidate_id_.clear();
    focusTagForRow({});
    clearSelection();
    setCurrentIndex({});
  }
}

void HierarchyTree::mouseReleaseEvent(QMouseEvent *event) {
  pending_tag_id_.clear();
  if (std::exchange(chip_press_row_, QPersistentModelIndex{}).isValid() && !drag_finished_ &&
      editor_.session.document().masks.find(chip_press_mask_)) {
    focusTagForRow({});
    finishControlAction(editor_.session.set_selection(chip_press_mask_));
  }
  // A kept press released without dragging is a plain click on its row.
  const bool kept_click = kept_press_row_.isValid();
  kept_press_row_ = QPersistentModelIndex{};
  if (std::exchange(drag_finished_, false)) { consumed_tag_press_ = false; event->accept(); return; }
  if (state_stroke_ && event->button() == Qt::LeftButton) {
    paintStateRows(event->position().toPoint());
    finishStateStroke(true); event->accept(); return;
  }
  if (std::exchange(consumed_tag_press_, false)) return;
  if (event->button() == Qt::LeftButton &&
      (std::exchange(pending_blank_selection_, false) || (state() == DragSelectingState && !kept_click))) {
    QTreeView::mouseReleaseEvent(event);
    std::vector<core::Uuid> selection;
    std::optional<core::Uuid> primary;
    for (const auto& row : selectedRowsInOrder()) {
      const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
      if (!editor_.session.document().contains_node(id)) continue;
      selection.push_back(id);
      if (row == currentIndex()) primary = id;
    }
    rename_candidate_id_.clear();
    focusTagForRow({});
    finishControlAction(editor_.session.set_selection(std::move(selection), primary));
    return;
  }
  const QPoint point = event->position().toPoint();
  const auto hit = indexAt(point);
  QString id;
  bool name_clicked{};
  if (event->button() == Qt::LeftButton && hit.isValid() && hit.data(kHierarchyStyledRole).toBool()) {
    const QString kind = hit.data(Qt::UserRole + 1).toString();
    const bool object_row = kind != QStringLiteral("artboard") &&
        kind != QStringLiteral("style-tag") &&
        !kind.startsWith(QStringLiteral("appearance-"));
    if (object_row) {
      const int depth = hit.data(kHierarchyDepthRole).toInt();
      const QRect row = visualRect(hit);
      const int name_left = hierarchy_control_x(kHierarchyNameLeft, depth) - hierarchy_px(4);
      const QRect name_hit(name_left, row.top(),
                           std::max(0, row.right() - hierarchy_px(40) - name_left), row.height());
      name_clicked = name_hit.contains(point);
      if (name_clicked) id = hit.data(Qt::UserRole).toString();
    }
  }

  // A click may sync the rows, so only use captured values afterward.
  QTreeView::mouseReleaseEvent(event);
  if (!name_clicked) return;
  const qint64 elapsed = rename_click_timer_.isValid()
      ? rename_click_timer_.elapsed() : -1;
  if (rename_candidate_id_ == id &&
      elapsed > QApplication::doubleClickInterval() && elapsed < 5000) {
    rename_candidate_id_.clear();
    const auto row = currentIndex();
    if (!row.isValid() || row.data(Qt::UserRole).toString() != id) return;
    editing_name_id_ = id;
    edit(row);
    return;
  }
  rename_candidate_id_ = id;
  rename_click_timer_.restart();
}

void HierarchyTree::mouseDoubleClickEvent(QMouseEvent *event) {
  rename_candidate_id_.clear();
  rename_click_timer_.invalidate();
  if (const auto row = indexAt(event->position().toPoint()); row.isValid()) {
    if (row.data(kHierarchyHasCustomControlsRole).toBool() &&
        hierarchy_custom_controls_rect(visualRect(row), row).contains(event->position().toPoint()))
      { mousePressEvent(event); return; }
    if (nodeTagAt(row, event->position().toPoint())) {
      const auto graphs = row.data(kHierarchyGraphsRole).toStringList();
      activateGraphTag(row, {core::Uuid{row.data(Qt::UserRole).toString().toStdString()}, core::Uuid{graphs.front().toStdString()}}, true);
      event->accept(); return;
    }
    if (const auto graph = nodeRowGraph(row); graph && row.parent().isValid()) { activateGraphTag(row.parent(), *graph, true); event->accept(); return; }
    // An FX Graph row opens its graph, like the card's Edit Graph.
    if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect") && node_graph_navigation()) {
      const core::Uuid definition{row.data(Qt::UserRole + 2).toString().toStdString()};
      const core::Uuid effect{row.data(Qt::UserRole).toString().toStdString()};
      const auto* effects = editor_.session.document().effects.effect_entries(definition);
      const auto found = effects ? std::ranges::find(*effects, effect, &core::EffectEntry::id) : decltype(effects->end()){};
      if (effects && found != effects->end() && found->type == core::EffectType::fx_graph) {
        node_graph_navigation()(core::NodeGraphRef{definition, effect}, std::nullopt);
        event->accept();
        return;
      }
    }
    const QRect rect = visualRect(row);
    if (event->button() == Qt::LeftButton && row.data(kHierarchyStyledRole).toBool() &&
        hierarchy_swatch_rect(rect, row.data(kHierarchyDepthRole).toInt()).contains(event->position().toPoint())) {
      const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
      consumed_tag_press_ = true;
      if (thumbnailActivated) thumbnailActivated(id);
      event->accept();
      return;
    }
    const bool physics = row.data(kHierarchyHasPhysicsRole).toBool();
    if ((physics && hierarchy_tag_rect(rect, true, physics).contains(event->position().toPoint())) ||
        styleTagAt(row, event->position().toPoint())) {
      mousePressEvent(event);
      return;
    }
  }
  QTreeView::mouseDoubleClickEvent(event);
}

QModelIndexList HierarchyTree::selectedRowsInOrder() const {
  auto rows = selectionModel()->selectedRows();
  const auto path = [](QModelIndex row) {
    std::vector<int> result;
    for (; row.isValid(); row = row.parent()) result.push_back(row.row());
    std::ranges::reverse(result);
    return result;
  };
  std::ranges::sort(rows, [&](const QModelIndex& a, const QModelIndex& b) { return path(a) < path(b); });
  return rows;
}

std::vector<core::EffectSelection> HierarchyTree::selectedEffects() const {
  std::vector<core::EffectSelection> effects;
  for (const auto& row : selectedRowsInOrder())
    if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect"))
      effects.push_back({core::Uuid{row.data(Qt::UserRole + 2).toString().toStdString()},
                         core::Uuid{row.data(Qt::UserRole).toString().toStdString()}});
  return effects;
}

void HierarchyTree::dragEnterEvent(QDragEnterEvent *event) {
  clearDropPreview();
  if (appearance_effects_drag_) {
    dragged_effects_.clear();
    appearance_effects_drag_ = false;
  }
  if (event->mimeData()->hasFormat(QString::fromLatin1(kAppearanceRowsMime))) {
    // Only effects leave the Appearance list; its other rows must not read as object drags.
    dragged_effects_ = appearance_drag_effects(event->mimeData());
    appearance_effects_drag_ = !dragged_effects_.empty();
    if (!appearance_effects_drag_) {
      event->ignore();
      return;
    }
  }
  if (event->mimeData()->hasFormat(kMaterialMime)) {event->setDropAction(Qt::CopyAction);event->accept();return;}
  if (dragged_audio_fx_) { event->setDropAction(Qt::MoveAction); event->accept(); return; }
  if (ownerTagMime(event->mimeData())) {
    if (event->source() && event->source() != this) { event->ignore(); return; }
    event->setDropAction(ownerTagAction(event->modifiers(), event->mimeData()->data(tag_mime).split('\n')[1] == "graph"));
    event->accept(); return;
  }
  if(event->mimeData()->hasFormat("application/x-vecto-attachment-role")){event->setDropAction(Qt::CopyAction);event->accept();return;}
  if (resolve_appearance_drag(event->mimeData(), editor_.session.document()) ||
      swatch_drag_id(event->mimeData(), editor_.session.document()) || dragged_plain_color(event->mimeData())) {
    event->setDropAction(Qt::CopyAction);
    event->accept();
    return;
  }
  QTreeView::dragEnterEvent(event);
}

void HierarchyTree::dragMoveEvent(QDragMoveEvent *event) {
  clearDropPreview();
  if (audioFxDrag(event, false)) return;
  if (ownerTagMime(event->mimeData())) {
    if (ownerTagHoverTarget(event)) {
      event->setDropAction(ownerTagAction(event->modifiers(), event->mimeData()->data(tag_mime).split('\n')[1] == "graph")); event->accept();
    } else event->ignore();
    return;
  }
  if(event->mimeData()->hasFormat("application/x-vecto-attachment-role")){event->setDropAction(Qt::CopyAction);event->accept();return;}
  if (swatchDragEvent(event, false)) return;
  if (resolve_appearance_drag(event->mimeData(), editor_.session.document())) {
    if (appearanceOwnerAt(event->position().toPoint())) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
    } else {
      event->ignore();
    }
    return;
  }
  if (dragged_artboard_ && event->modifiers().testFlag(Qt::AltModifier)) {
    drop_preview_ = artboardPlacementPreview(event->position().toPoint());
    viewport()->update();
    if (drop_preview_) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
    } else {
      event->ignore();
    }
    return;
  }
  QTreeView::dragMoveEvent(event);
  if (!dragged_artboard_ && !dragged_style_ && dragged_effects_.empty()) {
    if (!event->mimeData()->hasFormat(QStringLiteral("application/x-qabstractitemmodeldatalist")))
      return;
    object_drop_position_ = event->position().toPoint();
    object_drop_modifiers_ = event->modifiers();
    refreshDropPreview();
    if (drop_preview_) {
      event->setDropAction(objectDropAction(event->modifiers()));
      event->accept();
    } else {
      event->ignore();
    }
  } else if (event->isAccepted()) {
    if (const auto row = indexAt(event->position().toPoint()); row.isValid()) {
      drop_preview_ = DropPreview{row, {}, dropIndicatorPosition(), std::nullopt,
                                 row.data(kHierarchyDepthRole).toInt()};
      viewport()->update();
    }
  }
}

void HierarchyTree::dropEvent(QDropEvent *event) {
  clearDropPreview();
  // QAbstractItemView::dropEvent does this, and only some paths below reach it. A tree left
  // in DraggingState starts its next drag from the old selection and keeps auto-scrolling.
  setState(NoState);
  stopAutoScroll();
  if (audioFxDrag(event, true)) return;
  // In-app (pen) drags have no platform source; dragged_effects_ is only set by our own drag
  // or a drag from the Appearance list.
  if ((!event->source() || event->source() == this || appearance_effects_drag_) && !dragged_effects_.empty()) {
    const auto effects = appearance_effects_drag_ ? std::exchange(dragged_effects_, {}) : dragged_effects_;
    appearance_effects_drag_ = false;
    // Alt copies effects; plain drags move them, between FX stacks too.
    const bool copy = event->modifiers().testFlag(Qt::AltModifier);
    if (copy && event->modifiers().testFlag(Qt::ControlModifier)) {
      reject(event, QStringLiteral("Single effects cannot be instanced; Ctrl+Alt-drag the Style tag to link its whole FX stack"));
      return;
    }
    const auto point = event->position().toPoint();
    const auto target = indexAt(point);
    std::optional<core::Uuid> anchor;
    bool inside = false;
    const bool after = dropIndicatorPosition() == QAbstractItemView::BelowItem;
    // Below every row keeps the effects' own stack, outside groups.
    core::Uuid scope = effects.front().definition;
    if (target.isValid()) {
      const auto kind = target.data(Qt::UserRole + 1).toString();
      const core::Uuid id{target.data(Qt::UserRole).toString().toStdString()};
      if (kind == QStringLiteral("appearance-effect")) {
        scope = core::Uuid{target.data(Qt::UserRole + 2).toString().toStdString()};
        anchor = id;
        inside = dropIndicatorPosition() == QAbstractItemView::OnItem;
      } else if (kind == QStringLiteral("appearance-add-effect")) {
        scope = core::Uuid{target.data(Qt::UserRole + 2).toString().toStdString()};
        const auto group = target.data(Qt::UserRole + 3).toString();
        if (!group.isEmpty()) { anchor = core::Uuid{group.toStdString()}; inside = true; }
      } else if (kind == QStringLiteral("style-tag")) {
        scope = id;
      } else if (kind == QStringLiteral("appearance-entry")) {
        scope = core::Uuid{target.data(kHierarchyStyleIdRole).toString().toStdString()};
      } else if (const auto style = styleTagAt(target, point)) {
        scope = *style;
      } else if (editor_.session.document().contains_node(id)) {
        scope = id;
      } else {
        reject(event, QStringLiteral("Drop on an object, a Style, an FX group or between effects"));
        return;
      }
    }
    const auto result = copy ? editor_.effects.copy_effects(effects, scope, anchor, after, inside)
                             : editor_.effects.move_effects(effects, anchor, after, inside, scope);
    if (!result.ok) { reject(event, QString::fromStdString(result.message)); return; }
    // The row a tree drag highlighted stays selected, so a following Delete acts on it.
    if (!copy && event->source() == this)
      if (const auto moved = core::field_effect(editor_.session.document(), effects.back().effect))
        (void)editor_.session.select_effect(moved);
    event->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction);
    acceptDrop(event);
    return;
  }
  if (ownerTagDrop(event)) return;
  if(event->mimeData()->hasFormat("application/x-vecto-attachment-role")) {
    auto row=indexAt(event->position().toPoint());
    if(row.isValid()&&row.data(Qt::UserRole+1).toString()=="attachment-tag")row=row.parent();
    if(!row.isValid()){event->ignore();return;}
    const core::Uuid owner{row.data(Qt::UserRole).toString().toStdString()};
    const core::Uuid role{QString::fromUtf8(event->mimeData()->data("application/x-vecto-attachment-role")).toStdString()};
    const auto* null=editor_.session.document().find_group(owner);
    if(!null||!null->children.empty()||!editor_.session.document().attachments.attachment_role(role)){event->ignore();return;}
    (void)editor_.session.set_selection({owner},owner);const auto result=editor_.physics.assign_attachment_role(role);
    finishControlAction(result);if(result.ok){event->setDropAction(Qt::CopyAction);event->accept();}else event->ignore();return;
  }
  if (swatchDragEvent(event, true)) return;
  if (const auto *resolved = resolve_appearance_drag(
          event->mimeData(), editor_.session.document())) {
    const auto owner = appearanceOwnerAt(event->position().toPoint());
    if (!owner) {
      reject(event, QStringLiteral(
          "Drop Fill or Stroke settings onto a drawable object row"));
      return;
    }
    const core::AppearanceEntry source = *resolved;
    const auto result = editor_.appearance.apply_appearance_entry(*owner, source);
    if (!result.ok) {
      reject(event, QString::fromStdString(result.message));
      return;
    }
    setAccessibleDescription(source.kind == core::AppearanceEntryKind::fill
        ? QStringLiteral("Fill settings applied to object row")
        : QStringLiteral("Stroke settings applied to object row"));
    event->setDropAction(Qt::CopyAction);
    acceptDrop(event);
    return;
  }

  if (!dragged_style_ && !dragged_artboard_) {
    dropHierarchyObjects(event);
    return;
  }
  if (dragged_artboard_ && event->modifiers().testFlag(Qt::AltModifier)) {
    const auto preview = artboardPlacementPreview(event->position().toPoint());
    const auto source = *dragged_artboard_;
    dragged_artboard_.reset();
    if (!preview) {
      reject(event, QStringLiteral("Drop the artboard between artboards to duplicate it, or into another artboard to place it"));
      return;
    }
    core::ActionResult result;
    if (preview->target) {
      result = editor_.artboards.place_artboard_at(source, *preview->target);
    } else {
      const auto index = std::size_t(preview->anchor.row() + (preview->position == BelowItem ? 1 : 0));
      result = editor_.artboards.duplicate_artboard(source, core::make_uuid_v7(), index);
    }
    if (!result.ok) {
      reject(event, QString::fromStdString(result.message));
      return;
    }
    event->setDropAction(Qt::CopyAction);
    acceptDrop(event);
    return;
  }
  const auto target_row = indexAt(event->position().toPoint());
  if (!target_row.isValid()) {
    reject(event, QStringLiteral("Choose a before, inside, or after target"));
    return;
  }
  if (dragged_style_) {
    auto owner_row = target_row;
    auto kind = owner_row.data(Qt::UserRole + 1).toString();
    while (owner_row.isValid() && (kind == QStringLiteral("style-tag") ||
                                   kind.startsWith(QStringLiteral("appearance-")))) {
      owner_row = owner_row.parent();
      if (owner_row.isValid())
        kind = owner_row.data(Qt::UserRole + 1).toString();
    }
    if (!owner_row.isValid() || kind == QStringLiteral("artboard")) {
      reject(event,
             QStringLiteral("Style tags require a drawable object owner"));
      return;
    }
    const core::Uuid owner{owner_row.data(Qt::UserRole).toString().toStdString()};
    const auto *appearance = editor_.session.document().appearance.appearance_of(owner);
    if (!appearance) {
      reject(event, QStringLiteral("Target does not support Style tags"));
      return;
    }
    std::size_t index = appearance->style_tags.size();
    auto style_target = target_row;
    while (style_target.isValid() &&
           style_target.data(Qt::UserRole + 1).toString() != QStringLiteral("style-tag"))
      style_target = style_target.parent();
    if (style_target.isValid()) {
      const core::Uuid before{style_target.data(Qt::UserRole).toString().toStdString()};
      const auto found = std::ranges::find(appearance->style_tags, before);
      if (found != appearance->style_tags.end()) {
        index =
            static_cast<std::size_t>(found - appearance->style_tags.begin());
        if (dropIndicatorPosition() == QAbstractItemView::BelowItem)
          ++index;
      }
    }
    core::ActionResult result;
    const auto modifiers = event->modifiers();
    if (modifiers.testFlag(Qt::AltModifier) &&
        modifiers.testFlag(Qt::ControlModifier))
      result = editor_.styles.link_style_tag(*dragged_style_, owner, index);
    else if (modifiers.testFlag(Qt::AltModifier))
      result = editor_.styles.copy_style_tag(*dragged_style_, owner, index);
    else
      result = editor_.styles.move_style_tag(*dragged_style_, owner, index);
    dragged_style_.reset();
    if (!result.ok) {
      reject(event, QString::fromStdString(result.message));
      return;
    }
    setAccessibleDescription(
        QStringLiteral("Style tag drop accepted at exact ordered target"));
    acceptDrop(event);
    return;
  }
  if (dragged_artboard_) {
    auto board_row = target_row;
    while (board_row.parent().isValid())
      board_row = board_row.parent();
    std::size_t index = static_cast<std::size_t>(board_row.row());
    if (dropIndicatorPosition() == QAbstractItemView::BelowItem)
      ++index;
    const auto &boards = editor_.session.document().artboards();
    const auto source = std::ranges::find(boards, *dragged_artboard_,
                                          &core::ArtboardIntent::id);
    if (source != boards.end() &&
        static_cast<std::size_t>(source - boards.begin()) < index)
      --index;
    if (index >= boards.size())
      index = boards.size() - 1;
    const auto result = editor_.artboards.reorder_artboard(*dragged_artboard_, index);
    dragged_artboard_.reset();
    if (!result.ok) {
      reject(event, QString::fromStdString(result.message));
      return;
    }
    acceptDrop(event);
    return;
  }
}

bool HierarchyTree::swatchDragEvent(QDropEvent *event, bool drop) {
  if (event->mimeData()->hasFormat(kMaterialMime)) {
    // Assignment targets the hit row. Hierarchy insertion geometry deliberately
    // promotes non-object tag rows to their parent and is only for reparenting.
    const auto row=indexAt(event->position().toPoint()).siblingAtColumn(0);
    const bool tag=row.data(Qt::UserRole+1).toString()==QStringLiteral("material-tag");
    const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
    return handle_material_drop(editor_,event,row.isValid()?std::vector{id}:std::vector<core::Uuid>{},tag,drop,changed_,failed_);
  }
  if (!swatch_drag_id(event->mimeData(), editor_.session.document()) && !dragged_plain_color(event->mimeData()))
    return false;
  std::vector<core::AnimationPropertyAddress> targets;
  if (const auto owner = appearanceOwnerAt(event->position().toPoint()))
    targets = swatch_object_targets(editor_, *owner, swatchStrokeActive && swatchStrokeActive()
        ? core::AppearanceEntryKind::stroke : core::AppearanceEntryKind::fill);
  const bool handled = handle_swatch_drop(editor_, event, this, targets, drop, changed_, failed_);
  if (drop && event->isAccepted()) setAccessibleDescription(QStringLiteral("Swatch applied to object row"));
  return handled;
}

std::optional<core::Uuid> HierarchyTree::appearanceOwnerAt(
const QPoint &point) const {
  auto owner_row = indexAt(point);
  while (owner_row.isValid()) {
    const QString kind = owner_row.data(Qt::UserRole + 1).toString();
    if (kind != QStringLiteral("style-tag") &&
        !kind.startsWith(QStringLiteral("appearance-"))) break;
    owner_row = owner_row.parent();
  }
  if (!owner_row.isValid() ||
      owner_row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard")) return std::nullopt;
  const core::Uuid owner{owner_row.data(Qt::UserRole).toString().toStdString()};
  return editor_.session.document().appearance.appearance_of(owner)
      ? std::optional<core::Uuid>{owner} : std::nullopt;
}

std::vector<core::Uuid> HierarchyTree::selectedArtboards() const {
  std::vector<core::Uuid> ids;
  for (const auto& row : selectedRowsInOrder())
    if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard"))
      ids.emplace_back(row.data(Qt::UserRole).toString().toStdString());
  return ids;
}

void HierarchyTree::acceptDrop(QDropEvent *event) {
  event->acceptProposedAction();
  QTimer::singleShot(0, this, [this] {
    changed_();
    doItemsLayout();
    viewport()->update();
  });
}

void HierarchyTree::finishControlAction(const core::ActionResult &result) {
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return;
  }
  changed_();
}

void HierarchyTree::reject(QDropEvent *event, QString message) {
  event->ignore();
  setAccessibleDescription(QStringLiteral("Invalid hierarchy drop: ") +
                           message);
  QToolTip::showText(vecto::ui::TabletInput::cursor_position(), message, this);
  failed_(std::move(message));
}

}  // namespace vecto::ui::windows
#include "vecto/core/image_commands.hpp"
