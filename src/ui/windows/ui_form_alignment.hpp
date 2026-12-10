#pragma once

#include <QtCore/QEvent>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QWidget>

#include <algorithm>

namespace vecto::ui::windows {

class FormLabelAlignment final : public QObject {
 public:
  explicit FormLabelAlignment(QFormLayout& form);

 private:
  bool eventFilter(QObject*, QEvent* event) override;

  void refresh();

  QFormLayout& form_;
};

void prepare_form_label_alignment(QLayout* layout);

void align_form_labels(QWidget* widget);

}  // namespace vecto::ui::windows
