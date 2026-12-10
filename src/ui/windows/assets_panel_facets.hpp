#pragma once

#include "menu_button.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QMenu>
#include <functional>

namespace vecto::ui::windows {
// A normal keyboard-accessible menu, kept open while checking several values.
class AssetFacetMenu final : public QMenu {
 public:
  using QMenu::QMenu;
 protected:
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && toggle(actionAt(event->position().toPoint()))) return;
    QMenu::mouseReleaseEvent(event);
  }
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Space && toggle(activeAction())) return;
    QMenu::keyPressEvent(event);
  }
 private:
  static bool toggle(QAction* action) {
    if (!action || !action->isCheckable() || !action->isEnabled()) return false;
    action->trigger();
    return true;
  }
};

class AssetFacetButton final : public MenuButton {
 public:
  struct Option { QString value, label, tooltip{}; };
  explicit AssetFacetButton(QString title, QWidget* parent) : MenuButton(parent), title_(std::move(title)) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumWidth(60);
    setAccessibleName(title_);
    menu_ = new AssetFacetMenu(this);
    setMenu(menu_);
    set_options({});
  }
  [[nodiscard]] QStringList values() const { return values_; }
  [[nodiscard]] QString label(const QString& value) const {
    for (const auto& option : options_) if (option.value == value) return option.label;
    return value.isEmpty() ? QString("Imported assets") : value;
  }
  void set_values(QStringList values) {
    values.removeDuplicates();
    if (values == values_) return;
    values_ = std::move(values);
    update_checks();
    if (changed) changed();
  }
  void set_options(QList<Option> options) {
    options_ = std::move(options);
    menu_->clear();
    auto* all = menu_->addAction("All " + title_.toLower());
    connect(all, &QAction::triggered, this, [this] { set_values({}); });
    menu_->addSeparator();
    for (const auto& option : options_) {
      auto* action = menu_->addAction(option.label);
      action->setData(option.value);
      action->setToolTip(option.tooltip);
      action->setCheckable(true);
      connect(action, &QAction::triggered, this, [this, value = option.value](bool checked) {
        auto values = values_;
        if (checked) values.push_back(value); else values.removeAll(value);
        set_values(std::move(values));
      });
    }
    update_checks();
  }
  std::function<void()> changed;
 private:
  void update_checks() {
    for (auto* action : menu_->actions())
      if (action->isCheckable()) action->setChecked(values_.contains(action->data().toString()));
    // A compact, stable-width label; full active values remain available as chips.
    setText(values_.isEmpty() ? title_ : QString("%1 (%2)").arg(title_).arg(values_.size()));
    QStringList labels;
    for (const auto& value : values_) labels.push_back(label(value));
    setToolTip(labels.isEmpty() ? "All " + title_.toLower() : labels.join(", "));
  }
  QString title_;
  QStringList values_;
  QList<Option> options_;
  AssetFacetMenu* menu_{};
};
}  // namespace vecto::ui::windows
