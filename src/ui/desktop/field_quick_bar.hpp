#pragma once

#include <QtWidgets/QScrollArea>

#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }

namespace vecto_desktop {

// Selected Fields' compact top-bar controls. Borrows the window's editor; Qt owns
// the widgets. Property editing and animation use the shared Attributes bindings.
class FieldQuickBar final : public QScrollArea {
 public:
  FieldQuickBar(vecto::core::EditorServices& editor, std::function<void()> changed,
                std::function<void()> preview, std::function<void(QString)> failed,
                std::function<void()> remap, QWidget* parent);
  ~FieldQuickBar() override;

  void sync(bool available = true);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto_desktop
