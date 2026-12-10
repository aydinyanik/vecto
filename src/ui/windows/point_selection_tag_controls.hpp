#pragma once
#include "property_reset.hpp"

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include <QtWidgets/QLabel>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <functional>

namespace vecto::ui::windows {

class PointSelectionTagControls final : public QWidget {
 public:
  PointSelectionTagControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> activate_nodes, std::function<void(QString)> failed,
      QWidget* parent = nullptr);

  void refresh();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  QPushButton* button(QVBoxLayout* layout, const char* text, const char* name,
                      std::function<core::ActionResult()> action);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;
  std::function<void()> changed_, activate_nodes_;
  std::function<void(QString)> failed_;
  QPushButton *create_{}, *edit_{};
  core::Uuid name_target_;
  QLineEdit* name_{};
  QLabel *count_{}, *state_{};
  std::vector<QPushButton*> members_;
};

} // namespace vecto::ui::windows
