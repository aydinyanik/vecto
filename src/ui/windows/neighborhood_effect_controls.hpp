#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "neighborhood_matrix.hpp"
#include "neighborhood_named_presets.hpp"
#include "vecto/core/effect_animation.hpp"
#include <bitset>
#include <QtCore/QChar>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtCore/QPoint>
#include <QtCore/QSignalBlocker>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class NeighborhoodEffectControls final : public QWidget {
 public:
  using Settings = core::NeighborhoodSettings;
  using Patch = core::NeighborhoodPatch;
  using SelectionProvider = std::function<std::vector<core::EffectSelection>()>;
  NeighborhoodEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~NeighborhoodEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  struct Target { core::EffectSelection selection; Settings settings; };
  enum class MatrixAction { reset, clear, fill, normalize, invert, clockwise, counterclockwise, horizontal, vertical };
  struct Number { ui::ScrubbableDoubleSpinBox* control; double Settings::* member; };
  std::vector<Target> targets() const;
  bool mask_mode() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  std::vector<core::AnimationPropertyAddress> cell_addresses() const;
  void bind(QWidget* field, AnimationKeyButton::AddressProvider provider);
  QWidget* labeled(const char* label, QWidget* field);
  ui::ScrubbableDoubleSpinBox* numeric(const char* label, const char* name, double low, double high, double value, double step);
  ui::ScrubbableDoubleSpinBox* number(const char* label, const char* name, double Settings::* member,
      std::optional<double> Patch::* edit, double low, double high, double step);
  template<class T> QComboBox* combo(const char* label, const char* name, T Settings::* member,
      std::optional<T> Patch::* edit, QStringList choices) {
    auto* field = new QComboBox(this); field->setObjectName(QString("Neighborhood_") + name);
    field->setAccessibleName(label); field->addItems(choices); field->setPlaceholderText(QString(QChar(0x2014)));
    bind(field, [this, name] { return addresses(std::string("neighborhood.") + name); });
    combo_refresh_.push_back([field, member](const std::vector<Target>& entries) {
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& entry) { return entry.settings.*member != first; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed", mixed);
      field->setCurrentIndex(mixed ? -1 : static_cast<int>(first));
    });
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int value) {
      if (refreshing_ || value < 0) return; Patch p; p.*edit = static_cast<T>(value); apply(p, "Set Neighborhood Mode");
    });
    bind_property_default(field, Settings{}.*member, [this, edit](T value) { Patch p; p.*edit = value; apply(p, "Reset Neighborhood Mode"); });
    return field;
  }
#include "neighborhood_effect_editing.inc"
#include "neighborhood_effect_actions.inc"
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  bool active_{}, refreshing_{}, painting_{};
  Settings shown_;
  std::vector<Target> gesture_start_;
  // Closing also ends matrix painting and releases a matrix-owned mouse grab.
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] {
        painting_ = false; gesture_start_.clear();
        if (auto* grabber = QWidget::mouseGrabber(); grabber && matrix_->isAncestorOf(grabber)) grabber->releaseMouse();
      }};
  std::bitset<core::kNeighborhoodCells> cell_selection_, painted_;
  std::size_t anchor_{core::kNeighborhoodCenter};
  QPoint paint_position_;
  std::vector<Number> numbers_;
  std::vector<std::function<void(const std::vector<Target>&)>> combo_refresh_;
  NeighborhoodMatrix* matrix_{};
  QComboBox *size_{}, *combine_{}, *normalize_{}, *brush_mode_{};
  QToolButton* presets_{}; QMenu* preset_menu_{};
  QCheckBox* brush_{}; QWidget *brush_row_{}, *direction_buttons_{};
  MixedStateCheckBox *clamp_{}, *absolute_{};
  ui::ScrubbableDoubleSpinBox *cell_value_{}, *brush_value_{}, *divisor_{}, *offset_{},
      *direction_{}, *distance_{}, *depth_{}, *strength_{};
};
}  // namespace vecto::ui::windows
