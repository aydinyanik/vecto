#pragma once
#include <QtWidgets/QWidget>
#include "edit_gesture.hpp"
#include <functional>
#include <cstdint>
#include <string>

class QLabel;
class QTreeWidget;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class SelectionRuleList;
class SelectionObjectControls final : public QWidget {
 public:
  SelectionObjectControls(core::EditorServices&, std::function<void()> changed, std::function<void()> preview,
                          std::function<void(QString)> failed, QWidget* parent);
  ~SelectionObjectControls() override;
  int refresh();
 private:
  void stream(const char* property, SelectionRuleList*);
  void submit(const char* property, SelectionRuleList*);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  EditGesture edit_;
  SelectionRuleList *include_{}, *exclude_{};
  QLabel* count_{};
  QTreeWidget* members_{};
  std::string preview_key_;
};
}
