#pragma once

#include <QtCore/QByteArray>
#include <QtWidgets/QWidget>

#include <string>
#include <vector>

class QCheckBox;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace vecto::ui::windows {

class CanvasSeparationPreview;

// Separations Preview dock panel (docs/features/pdf-export.md section 5): Overprint
// Preview shows the active artboard's printing plates on the canvas; the list hides
// or shows each plate and reads the ink amounts under the canvas cursor. View state
// only: nothing here is authored, saved or undoable.
class SeparationsPreviewPanel final : public QWidget {
 public:
  SeparationsPreviewPanel(CanvasSeparationPreview& preview, QWidget* parent = nullptr);

 protected:
  void changeEvent(QEvent* event) override;

 private:
  void refresh();
  void rebuild_rows();
  void update_icons();
  void toggle(QTreeWidgetItem* item);

  CanvasSeparationPreview& preview_;
  QCheckBox* enabled_{};
  QLabel* status_{};
  QTreeWidget* plates_{};
  QLabel* total_{};
  QLabel* notes_{};
  std::vector<std::string> names_;  // Plate names of the shown rows, in plate order.
  std::vector<bool> icon_rows_;     // Visibility the row icons show.
  QByteArray icon_tint_;
};

}  // namespace vecto::ui::windows
