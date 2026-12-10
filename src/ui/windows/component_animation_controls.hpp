#pragma once
#include "animation_key_button.hpp"
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtWidgets/QWidget>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class QEvent;
class QFormLayout;

namespace vecto::core {
class Document;
}  // namespace vecto::core

namespace vecto::ui::windows {
// Capability metadata only. Defaults, edits and transactions remain control-owned.
struct AuthoredControlBinding {
  bool animatable{false};
  QString label{};
  AnimationKeyButton::AddressProvider addresses{};
  std::string property{};
  bool compound{false}; // grouped marker, not a single-track clipboard target
};

AuthoredControlBinding affine_control_binding(
    std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)> addresses,
    std::string prefix="mapping_transform.",bool animatable=true);

AnimationKeyButton* bind_authored_key(core::EditorServices& editor,
    const AuthoredControlBinding& binding,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* field,QWidget* parent);

// Node-property adapter. Descriptor-driven panels pass their capability flag;
// fixed authored rows default to enabled. Both use the same component binding.
AnimationKeyButton* authored_property_key(core::EditorServices& editor,std::string property,
    std::function<void()> changed,std::function<void(QString)> failed,
    QWidget* field=nullptr,QWidget* parent=nullptr,bool animatable=true);

AnimationKeyButton* component_key(core::EditorServices& editor, QString label,
    AnimationKeyButton::AddressProvider addresses, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent,
    QWidget* field=nullptr);

// Form layouts keep their editor in a separate column; the same binding owns
// their leading key and label gutter, including non-animatable spacing.
QWidget* authored_property_label(core::EditorServices& editor,std::string property,
    QString text,QWidget* field,QWidget* parent,bool animatable,
    std::function<void()> changed,std::function<void(QString)> failed);

void show_component_numeric_mixed(ui::ScrubbableDoubleSpinBox& field,
    const core::Document& sampled,const std::vector<core::AnimationPropertyAddress>& addresses,double scale=1.0);

// Follow the existing control's explicit visibility, without reserving empty rows.
class ComponentKeyRow final : public QWidget {
 public:
  ComponentKeyRow(QWidget* field, AnimationKeyButton* key, QWidget* parent,QWidget* visibility_source=nullptr);
 protected:
  bool eventFilter(QObject* watched,QEvent* event) override;
 private:
  QWidget* field_;
};
class AuthoredControlBindings final {
 public:
  AnimationKeyButton* leading(core::EditorServices& editor,QWidget* field,
      const AuthoredControlBinding& binding,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent);

  QWidget* label(core::EditorServices& editor,QWidget* field,QString caption,const AuthoredControlBinding& binding,
      std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent);

  struct Row {QWidget* widget; AnimationKeyButton* key;};
  Row row(core::EditorServices& editor,QWidget* field,const AuthoredControlBinding& binding,
      std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent);

  // Convert an existing form row without putting its old label before the key.
  // Callers discard their old label pointer; visibility follows the input.
  static std::pair<int,QString> takeFormRow(QFormLayout& form,QWidget* field);
  Row formRow(core::EditorServices& editor,QFormLayout& form,QWidget* field,AuthoredControlBinding binding,
      std::function<void()> changed,std::function<void(QString)> failed);

  void refresh();
 private:
  std::vector<QPointer<AnimationKeyButton>> keys_;
};
} // namespace vecto::ui::windows
