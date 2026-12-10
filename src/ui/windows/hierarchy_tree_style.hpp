#pragma once

#include "ui_icons.hpp"

#include <QtCore/QByteArray>
#include <QtCore/QModelIndex>
#include <QtGui/QHelpEvent>
#include <QtGui/QPainter>
#include <QtGui/QPixmapCache>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QTreeWidget>

#include <algorithm>
#include <functional>

namespace vecto::ui::windows {

enum HierarchyItemRole : int {
  kHierarchyStyledRole = Qt::UserRole + 20,
  kHierarchyNameRole,
  kHierarchyDepthRole,
  kHierarchyAncestorLinesRole,
  kHierarchyHasNextSiblingRole,
  kHierarchyHasChildrenRole,
  kHierarchyExpandedRole,
  kHierarchyEnabledRole,
  kHierarchyEnabledAvailableRole,
  kHierarchyVisibilityRole,
  kHierarchyLocksRole,
  kHierarchySwatchRole,
  kHierarchyHasFxRole,
  kHierarchyActiveArtboardRole,
  kHierarchyHasPhysicsRole,
  kHierarchyPhysicsEnabledRole,
  kHierarchyFocusedTagRole,
  kHierarchyFxRowsRole,
  kHierarchyWarningRole,
  kHierarchyPhysicsLabelRole,
  kHierarchyDragSourceRole,
  kHierarchyStyleTagsRole,
  kHierarchyStyleIdRole,
  kHierarchyFocusedStyleRole,
  kHierarchyExpandedStylesRole,
  kHierarchyDisabledStylesRole,
  kHierarchyStyleTooltipsRole,
  kHierarchyFieldLayerRole,
  kHierarchyOperationRole,
  kHierarchyGraphsRole, kHierarchyGraphNamesRole, kHierarchyDisabledGraphsRole, kHierarchyFocusedGraphRole,
  kHierarchyTagEnabledRole,  // a tag row's own switch when kHierarchyEnabledRole also reflects its stack
  kHierarchyCompactRole,  // a hierarchy without the object visibility/lock columns
  kHierarchyCompactIconRole,
  kHierarchyDetailRole,
  kHierarchyTrailingSpaceRole,
  kHierarchyMaskChipsRole,  // an FX/FX Group/Fill/Stroke row's Masks (hierarchy_mask_rows.hpp)
  kHierarchyRowOwnerRole,   // the owning object of an appearance row
  kHierarchyMaskTargetRole, // a Mask row's pill: the object's own Fill or Stroke it masks
  kHierarchyMaskLinkedRole, // a linked Mask (its name shows the chain link)
  kHierarchyFillReferenceRole, // Fill Reference line art (its name shows a droplet)
  kHierarchyMaterialRole,   // Material resource identity for transient relationship hover
  kHierarchyStruckRole,     // an FX skipped inside a repeating FX Group: its name is struck through
  kHierarchyHasCustomControlsRole,
  // A Fill or Stroke row of a Rasterize node: the node (AppearanceTarget::node).
  kAppearanceTargetNodeRole,
  // An FX row of an object's node graph: selecting it selects the node; it has no stack
  // commands (reorder, copy, delete or Jump to FX).
  kAppearanceGraphRowRole,
  kHierarchyCharacterRole,  // a character root (Character Definition): a figure icon instead of the swatch
};

enum class HierarchyTagFocus { none, fx, physics, constraint };

inline constexpr int hierarchy_px(int value) noexcept { return (value * 3 + 2) / 4; }

inline constexpr int kHierarchyRowHeight = hierarchy_px(42);
inline constexpr int kHierarchyDepthIndent = hierarchy_px(22);
inline constexpr int kHierarchyEnableLeft = hierarchy_px(18);
inline constexpr int kHierarchyVisibilityLeft = hierarchy_px(50);
inline constexpr int kHierarchyDisclosureLeft = hierarchy_px(82);
inline constexpr int kHierarchySwatchLeft = hierarchy_px(108);
inline constexpr int kHierarchyNameLeft = hierarchy_px(140);
inline constexpr int kHierarchyCompactNameLeft = hierarchy_px(52);

int hierarchy_control_x(int base, int depth) noexcept;
QRect hierarchy_add_button_rect(const QRect& row, int name_left, const QStringList& labels, int slot, QFont font);
void paint_hierarchy_add_button(QPainter&, const QRect&, const QString&);

// Tag rows with their own on/off switch in the enable column: constraint, FX and Style tags.
inline bool hierarchy_tag_toggle(const QModelIndex& index) {
  const auto kind = index.data(Qt::UserRole + 1).toString();
  return (kind == QStringLiteral("constraint-tag") || kind == QStringLiteral("material-tag")) || kind == QStringLiteral("appearance-effect") ||
         kind == QStringLiteral("style-tag") || kind == QStringLiteral("audio-fx-tag") || kind == QStringLiteral("audio-fx-effect");
}
inline bool hierarchy_tag_enabled(const QModelIndex& index) {
  const auto own = index.data(kHierarchyTagEnabledRole);
  return own.isValid() ? own.toBool() : index.data(kHierarchyEnabledRole).toBool();
}

QRect hierarchy_tag_rect(const QRect& row, bool physics, bool has_physics,
                                int style_index = 0, int style_count = 1);

QRect hierarchy_swatch_rect(const QRect& row, int depth);

// The single Node tag badge; it expands the object's graph stack rows.
QRect hierarchy_graph_rect(const QRect& row, bool physics, int styles);
QRect hierarchy_custom_controls_rect(const QRect& row, const QModelIndex& index);
// Visibility/grouping key shared by an object's node-graph rows.
inline QString hierarchy_node_rows_key(const QString& owner) { return QStringLiteral("nodes:") + owner; }

class HierarchyItemDelegate final : public QStyledItemDelegate {
public:
  explicit HierarchyItemDelegate(QObject *parent = nullptr);
  std::function<QPixmap(const QModelIndex&, int)> thumbnail;
  std::function<QString(const QModelIndex&)> fx_preview_badge;
  // A Mask source's cached thumbnail for the mask chips, at a device height.
  std::function<QPixmap(const QString& source, int)> source_thumbnail;

  [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem &option,
                               const QModelIndex &index) const override;

  bool helpEvent(QHelpEvent* event, QAbstractItemView* view,
                 const QStyleOptionViewItem& option, const QModelIndex& index) override;

  QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &,
                        const QModelIndex &index) const override;

  void setEditorData(QWidget *editor, const QModelIndex &index) const override;

  void setModelData(QWidget *editor, QAbstractItemModel *model,
                    const QModelIndex &index) const override;

  void updateEditorGeometry(QWidget *editor,
                            const QStyleOptionViewItem &option,
                            const QModelIndex &index) const override;

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override;

private:
  void paintCompactRow(QPainter* painter, const QStyleOptionViewItem& option,
                       const QModelIndex& index, const QRect& row, bool selected) const;

  static void paintDragSourceBorder(QPainter *painter, QRect row, int depth);
  static void paintStruckName(QPainter* painter, const QModelIndex& index, const QRect& rect);

  static void paintIcon(QPainter *painter, QStringView name,
                        const QRect &target, QColor color,
                        const QWidget *widget);

  void paintPlainRow(QPainter *painter,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &index, const QRect &row,
                     bool selected) const;
  void paintMaskChips(QPainter* painter, const QRect& row, const QVariantList& chips, bool selected) const;

  static void paintHierarchyLines(QPainter *painter,
                                  const QStyleOptionViewItem &option,
                                  const QModelIndex &index, int depth);
};

void annotate_hierarchy_rows(QTreeWidget &tree);

} // namespace vecto::ui::windows
