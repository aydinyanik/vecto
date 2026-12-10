#pragma once

#include "edit_gesture.hpp"
#include "vecto/core/barcode.hpp"

#include <QtWidgets/QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {
template<class Base> class QrPayloadField;
class BarcodeSegmentsControls final : public QWidget {
 public:
  BarcodeSegmentsControls(core::EditorServices&, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* parent);
  ~BarcodeSegmentsControls() override;
  void refresh(const core::PropertyDescriptor&);

 private:
  void rebuild();
  void submit(bool stream);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture edit_;
  core::BarcodeIntent value_;
  QVBoxLayout* rows_{};
  QLabel* mixed_{};
  QPushButton* add_{};
  struct Row final {
    QWidget* widget{};
    QrPayloadField<QLineEdit>* text{};
    NumericField* eci{};
  };
  std::vector<Row> fields_;
  bool refreshing_{};
  bool retiring_{};
};
}
