#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <deque>
#include <functional>
#include <string>
#include <unordered_map>

class QFormLayout;
class QVBoxLayout;
class QPushButton;
class QToolButton;

namespace vecto::ui::windows {

// Custom / Asset: shared keyable rows filtered by their authored interface origin.
class CustomPropertyControls final : public QWidget {
 public:
  CustomPropertyControls(core::EditorServices& editor, std::function<void()> changed,
                         std::function<void(QString)> failed, QWidget* parent = nullptr, bool asset_interface = false);
  void refresh();
  void edit_interface() { edit_properties(); }

 private:
  void edit_properties(std::optional<core::CustomPropertyType> add = std::nullopt);
  [[nodiscard]] const core::PropertyDefinition* definition(std::string_view id) const;

  core::EditorServices& editor_;
  bool asset_interface_{};
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::unordered_map<core::Uuid, bool> group_visibility_;
  std::unordered_map<core::Uuid, QWidget*> group_sections_;  // Borrowed from body_; cleared before row retirement.
  QWidget* body_{};
  QVBoxLayout* column_{};
  QToolButton* add_{};
  QPushButton* edit_{};
  // Presentation of the current rows; the factory's views point into these.
  std::deque<std::string> texts_;
  std::deque<core::PropertyDefinition> definitions_;
  InspectorRefresh refresh_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
