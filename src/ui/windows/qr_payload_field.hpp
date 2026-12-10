#pragma once

#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <functional>
#include <type_traits>

namespace vecto::ui::windows {
// A retained text field owns its draft and native text undo until commit. Playback
// refreshes cannot replace an in-progress edit; Escape discards only that draft.
template<class Base>
class QrPayloadField final : public Base {
 public:
  explicit QrPayloadField(QWidget* parent) : Base(parent) {}
  std::function<void(std::string)> submitted;
  void refresh(const QString& value, bool mixed, bool preserve_draft = true) {
    if (preserve_draft && this->hasFocus() && dirty()) return;
    original_ = value;
    if (text() != value) assign(value);
    this->setPlaceholderText(mixed ? QStringLiteral("—") : hint);
    this->setProperty("vectoMixed", mixed);
    clear_dirty();
  }
  QString hint;
  void commit() {
    if (!dirty()) return;
    const auto value = text().toStdString();
    clear_dirty();
    if (submitted) submitted(value);
  }
 protected:
  void focusOutEvent(QFocusEvent* event) override { commit(); Base::focusOutEvent(event); }
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      assign(original_); clear_dirty(); event->accept(); return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        (std::is_same_v<Base, QLineEdit> || event->modifiers().testFlag(Qt::ControlModifier))) {
      commit(); event->accept(); return;
    }
    Base::keyPressEvent(event);
  }
 private:
  QString original_;
  QString text() const {
    if constexpr (std::is_same_v<Base, QLineEdit>) return Base::text();
    else return this->toPlainText();
  }
  void assign(const QString& value) {
    if constexpr (std::is_same_v<Base, QLineEdit>) this->setText(value);
    else this->setPlainText(value);
  }
  bool dirty() const {
    if constexpr (std::is_same_v<Base, QLineEdit>) return this->isModified();
    else return this->document()->isModified();
  }
  void clear_dirty() {
    if constexpr (std::is_same_v<Base, QLineEdit>) this->setModified(false);
    else this->document()->setModified(false);
  }
};
} // namespace vecto::ui::windows
