#pragma once
#include "edit_gesture.hpp"
#include "vecto/core/document_value_types.hpp"
#include <QtWidgets/QWidget>
#include <array>
#include <functional>
#include <vector>
class QComboBox;
class QLabel;
class QVBoxLayout;
class QBoxLayout;
namespace vecto::core { struct EditorServices; struct DimensionNumber; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class TypographyFamilyButton;
class TypographyWeightControl;
class TypographyComboBox;
class FontFamilyPopup;
class DimensionControls final : public QWidget {
 public:
  using Picker = std::function<void(std::vector<core::Uuid>, bool)>;
  using NumberAdder = std::function<void(QBoxLayout*, const core::DimensionNumber&)>;
  DimensionControls(core::EditorServices&, std::function<void()>, std::function<void(QString)>, Picker, NumberAdder, QWidget*);
  ~DimensionControls() override;
  std::size_t refresh();
 private:
  void setup_font(QVBoxLayout*);
  bool preview_font(const QString&);
  bool preview_font_property(std::string_view, core::PropertyValue);
  void hideEvent(QHideEvent*) override;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture font_gesture_;
  Picker pick_;
  std::vector<core::Uuid> targets_;
  std::array<QLabel*, 2> endpoints_{};
  std::array<QComboBox*, 3> choices_{};
  std::array<AnimationKeyButton*, 3> keys_{};
  QLabel* value_{};
  TypographyFamilyButton* font_{};
  FontFamilyPopup* font_popup_{};
  AnimationKeyButton* font_key_{};
  TypographyWeightControl* weight_{};
  TypographyComboBox* style_{};
  AnimationKeyButton* weight_key_{};
  AnimationKeyButton* style_key_{};
  QString current_family_, current_style_, font_options_key_, preview_family_;
  bool refreshing_{};
};
}
