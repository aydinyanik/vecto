#pragma once
#include "vecto/core/color_animation.hpp"
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtWidgets/QWidget>
#include <functional>
#include <string>
#include <vector>

class QMenu;

namespace vecto::core {
struct ActionResult;
struct AnimationPropertyAddress;
struct EditorServices;
enum class ComponentKeyCommand;
}  // namespace vecto::core

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}  // namespace vecto::ui

namespace vecto::ui::windows {
class AnimationFieldInteraction;
class AnimationFieldSurface;
struct SolvedFieldState;
class AttributeFieldBinding;
}  // namespace vecto::ui::windows

namespace vecto::ui::windows {
class AttributeNodeBinding;
class NodeFxFlyout;

// Compatibility name for existing panel bindings. This is now a non-visual
// controller, not a button; the authored field owns interaction and indication.
class AnimationKeyButton final : public QWidget {
 public:
  AnimationKeyButton(core::EditorServices& editor, std::string property,
                     std::function<void()> changed,
                     std::function<void(QString)> failed,
                     ui::ScrubbableDoubleSpinBox* field = nullptr,
                     QWidget* parent = nullptr);

  void setVisible(bool) override;
  QWidget* boundField() const;
  void bindField(QWidget* field);
  // Keep interaction on the whole field while placing feedback on a sub-control.
  void setFeedbackWidget(QWidget* widget);
  ~AnimationKeyButton() override;
  using AddressProvider=std::function<std::vector<core::AnimationPropertyAddress>()>;
  void setAddressProvider(AddressProvider provider);
  void setBeforeCommand(std::function<void()> callback);
  void setAvailable(bool available);

  void refresh();
  void refresh(const std::vector<core::AnimationPropertyAddress>& addresses,
               bool known_editable = false);

 private:
  void releaseField();
  void showSolved(const SolvedFieldState& solved, const std::vector<core::AnimationPropertyAddress>& addresses);
  void addAnimationActions(QMenu& parent);
  // Link Property / Link Settings… / Disconnect Link (LINK-001) for every field kind.
  void addLinkActions(QMenu& parent);
  void showLinkControls();

  void afterMenu(std::function<void()> command);

  void runMenu(core::ComponentKeyCommand command, core::ColorHueRoute route=core::ColorHueRoute::shortest);

  void apply(const core::ActionResult& result);

  std::vector<core::AnimationPropertyAddress> targets() const;
  // The tracks the field shows: a selected view node's overridden field shows its
  // Instance's override track (INSTANCE-002).
  std::vector<core::AnimationPropertyAddress> shownTargets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> keyTargets(
      std::vector<core::AnimationPropertyAddress> addresses) const;
  // Whether an address is a setting of a selected Instance's source that follows its master.
  bool linkedToMaster(const std::vector<core::AnimationPropertyAddress>& addresses) const;
  // The addresses graph tags drive: an FX parameter of a Style maps to the (selected) object carrying it.
  std::vector<core::AnimationPropertyAddress> graphTargets(const std::vector<core::AnimationPropertyAddress>& addresses) const;
  void run(core::ComponentKeyCommand command, core::ColorHueRoute route=core::ColorHueRoute::shortest);
  AddressProvider addresses_;
  std::function<void()> before_command_;
  core::EditorServices& editor_;
  std::string property_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QPointer<QWidget> bound_field_;
  QPointer<AnimationFieldSurface> surface_;
  QPointer<AnimationFieldInteraction> interaction_;
  QPointer<AttributeFieldBinding> field_binding_;
  QPointer<AttributeNodeBinding> node_binding_;
  QPointer<NodeFxFlyout> link_flyout_;
  QString base_description_;
};

}  // namespace vecto::ui::windows
