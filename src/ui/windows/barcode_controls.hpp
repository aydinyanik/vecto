#pragma once

#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class QBoxLayout;
class QComboBox;
class QLabel;
class QPushButton;
namespace vecto::core {
struct BarcodeIntent;
struct BarcodeProperty;
struct EditorServices;
struct PropertyDescriptor;
}
namespace vecto::ui {
class NumericField;
}

namespace vecto::ui::windows {
class AnimationKeyButton;

class BarcodeControls final : public QWidget {
 public:
  using NumberAdder = std::function<NumericField*(QBoxLayout*, const core::BarcodeProperty&)>;
  BarcodeControls(core::EditorServices&, std::function<void()> changed,
                  std::function<void(QString)> failed, NumberAdder, QWidget* parent);
  ~BarcodeControls() override;
  std::size_t refresh(const std::vector<core::PropertyDescriptor>&);
  // False while a per-symbology option shows its named values instead of the
  // numeric field the object panel owns.
  [[nodiscard]] bool shows_number(std::string_view id) const;

 private:
  struct Field final {
    std::string id;
    QWidget* row{};
    QLabel* label{};
    AnimationKeyButton* animation{};
    std::function<void(const core::PropertyDescriptor&)> update;
    // Named per-symbology values for Encoding Mode, Symbol Version, Mask and Rows.
    QWidget* choice_row{};
    QLabel* choice_label{};
    QComboBox* choices{};
    AnimationKeyButton* choice_animation{};
    int choice_symbology{-1};
    bool showing_choices{};
  };
  void use_example();
  void refresh_choices(Field&, const std::vector<core::PropertyDescriptor>&, bool available,
                       const core::BarcodeIntent* shared);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<Field> fields_;
  struct Section final {
    QWidget* title{};
    std::size_t first{};
    std::size_t end{};
  };
  std::vector<Section> sections_;
  QLabel* content_help_{};
  QLabel* diagnostic_{};
  QPushButton* use_example_{};
  InspectorRefresh refresh_;
  EditGesture color_edit_;
  class CompactAppearanceColorControl* background_{};
  bool retiring_{};
  bool refreshing_{};
};
}
