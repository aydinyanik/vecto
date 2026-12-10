#pragma once
#include <QtWidgets/QStyledItemDelegate>

namespace vecto_desktop {

// Combo popup rows drawn as a tree, with the connector lines of the Object Manager.
// Rows carry their place in the tree as item data; the item text stays the plain
// name, so the closed box shows just the name.
class RigBoneTreeDelegate final : public QStyledItemDelegate {
 public:
  enum Role {
    kBoneRole = Qt::UserRole,     // qulonglong: the Bone's index in the binding's route
    kDepthRole,                   // int
    kLastRole,                    // bool: no later sibling
    kContinuingRole,              // uint: RigWeightBoneRow::continuing
  };

  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
}  // namespace vecto_desktop
