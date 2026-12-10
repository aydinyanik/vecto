#pragma once
#include "inspector_refresh.hpp"
#include "paint_field_brush.hpp"
#include "../numeric_field_factory.hpp"

#include <QtGui/QIcon>
#include <QtGui/QPixmap>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QSignalBlocker>

#include <array>

namespace vecto::ui::windows {

// Paint Field Object page: how much detail it holds, its viewport Overlay color
// and Clear. Painted values are authored grid data, edited only by painting with
// the Paint Brush.
class PaintFieldControls final : public QWidget {
 public:
  PaintFieldControls(core::EditorServices& editor, std::function<void()> changed,
                     std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> owners_;
  bool loading_{};
  QLabel* heading_{};
  QPushButton* clear_{};
  QComboBox* overlay_{};
};

void add_paint_field_controls(QFormLayout& form, core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, InspectorRefresh* refresh = nullptr);

}  // namespace vecto::ui::windows
