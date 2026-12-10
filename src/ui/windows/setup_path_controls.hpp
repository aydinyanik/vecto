#pragma once
#include "vecto/core/custom_property.hpp"
#include <QtWidgets/QWidget>
#include <functional>

class QListWidget;
class QLineEdit;
namespace vecto::core { class Document; struct EditorServices; struct PropertyDescriptor; }
namespace vecto::ui::windows {
// Captured media is the default resource; choosing a target never reads a file.
class SetupPathSettings final : public QWidget {
 public:
  SetupPathSettings(const core::Document&, std::function<void()> changed, QWidget* parent);
  void set_property(const core::CustomProperty&);
  void apply(core::CustomProperty&) const;
 private:
  const core::Document& document_;
  QListWidget* targets_{};
  QLineEdit* source_{};
};
// The same native media plan/commit used by Python/MCP. Preparation is asynchronous
// and publication is refused if the captured editor state changed.
QWidget* make_setup_path_control(core::EditorServices&, const core::CustomProperty&,
    bool mixed, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent);
void refresh_setup_path_control(QWidget*, const core::PropertyDescriptor&);
}  // namespace vecto::ui::windows
