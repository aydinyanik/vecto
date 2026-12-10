#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QDialog>

#include <functional>
#include <optional>
#include <vector>

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QToolButton;
class QVBoxLayout;
class QWidget;

namespace vecto::ui::windows {

// Title icon color and default Lucide icon of an application dialog. Only
// warning and error dialogs show the icon.
enum class DialogTone { info, warning, error, question };

// Application-styled modal dialog: themed rounded frame, a title bar with a
// close button, an italic description strip, optional body widgets and a
// right-aligned action row. Replaces the
// platform QMessageBox/QInputDialog/QProgressDialog chrome. Stylesheet colors
// are canonical Dark values; the shared theme adapter translates them.
class ProductDialog : public QDialog {
 public:
  enum class ButtonRole { primary, destructive, secondary };

  ProductDialog(QWidget* parent, const QString& heading, const QString& message,
                DialogTone tone = DialogTone::info, QStringView icon = {});

  // Clicking calls done(result). Buttons appear in insertion order.
  QPushButton* add_button(const QString& text, int result, ButtonRole role = ButtonRole::secondary,
                          QStringView icon = {});
  QPushButton* add_cancel_button(const QString& text = QStringLiteral("Cancel"));
  // Enter activates the focused button, or this one from a text field.
  void set_default_button(QPushButton* button);
  // Focused when shown; the default button otherwise.
  void set_initial_focus(QWidget* widget) { initial_focus_ = widget; }
  // Appended under the message in the text column.
  void add_body(QWidget* widget);
  // Dense, resizable control editors with a fixed heading and right-aligned actions.
  void set_compact_editor();
  // Editors that supply their own footer drop the action gutter.
  void set_custom_footer();
  // Secondary, selectable text such as report paths or lists.
  QLabel* add_detail(const QString& text);
  [[nodiscard]] QLabel* message_label() const { return message_; }
  [[nodiscard]] QPushButton* clicked_button() const { return clicked_; }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void changeEvent(QEvent* event) override;
  void showEvent(QShowEvent* event) override;
  [[nodiscard]] QToolButton* close_button() const { return close_; }

 private:
  void apply_body_margins();
  void refresh_icons();

  struct IconButton {
    QPushButton* button;
    QString icon;
    ButtonRole role;
  };
  QWidget* top_{};
  QWidget* header_{};
  QLabel* title_icon_{};
  QToolButton* close_{};
  QLabel* message_{};
  QVBoxLayout* text_{};
  QHBoxLayout* actions_{};
  QPushButton* default_{};
  QPushButton* clicked_{};
  QWidget* initial_focus_{};
  QString title_icon_name_;
  DialogTone tone_{};
  bool compact_editor_{};
  bool custom_footer_{};
  QString applied_style_;
  std::vector<IconButton> icon_buttons_;
};

// Notice with a single Close button.
void show_message(QWidget* parent, DialogTone tone, const QString& heading, const QString& message);

// Confirm/Cancel question; true when confirmed. Destructive confirmations
// default to Cancel, others to the confirm button.
bool confirm_action(QWidget* parent, const QString& heading, const QString& message,
                    const QString& confirm_text,
                    ProductDialog::ButtonRole role = ProductDialog::ButtonRole::primary,
                    const QString& object_name = {});

// Single-line text prompt (replaces QInputDialog::getText).
class TextPromptDialog final : public ProductDialog {
 public:
  TextPromptDialog(QWidget* parent, const QString& heading, const QString& label,
                   const QString& text = {}, const QString& confirm_text = QStringLiteral("OK"));
  [[nodiscard]] QString text_value() const;
  void set_text_value(const QString& text);
  [[nodiscard]] QLineEdit* field() const { return field_; }

 private:
  QLineEdit* field_{};
};

// nullopt when cancelled. The text is returned as typed.
std::optional<QString> prompt_text(QWidget* parent, const QString& heading, const QString& label,
                                   const QString& text = {},
                                   const QString& confirm_text = QStringLiteral("OK"),
                                   const QString& object_name = {});
// Choice from a fixed list (replaces QInputDialog::getItem).
std::optional<QString> prompt_choice(QWidget* parent, const QString& heading, const QString& label,
                                     const QStringList& items, int current = 0,
                                     const QString& confirm_text = QStringLiteral("OK"));
// Whole number in the shared numeric scrub field (replaces QInputDialog::getInt).
std::optional<int> prompt_integer(QWidget* parent, const QString& heading, const QString& label,
                                  int value, int minimum, int maximum,
                                  const QString& confirm_text = QStringLiteral("OK"));

// Busy/progress feedback (replaces QProgressDialog). Not modal by default.
// A range of 0..0 shows an indeterminate bar. finish() closes it without
// reporting cancellation; Escape, the window close and Cancel call cancel().
class ProgressDialog final : public ProductDialog {
 public:
  ProgressDialog(QWidget* parent, const QString& heading, const QString& label,
                 const QString& cancel_text = QStringLiteral("Cancel"));
  void set_cancel_handler(std::function<void()> handler) { cancel_handler_ = std::move(handler); }
  void set_label_text(const QString& text);
  void set_range(int minimum, int maximum);
  void set_value(int value);
  [[nodiscard]] int value() const;
  [[nodiscard]] bool was_canceled() const { return canceled_; }
  [[nodiscard]] QProgressBar* bar() const { return bar_; }
  void cancel();
  void finish();

 protected:
  void reject() override;

 private:
  QProgressBar* bar_{};
  QPushButton* cancel_{};
  std::function<void()> cancel_handler_;
  bool canceled_{};
  bool finishing_{};
};

}  // namespace vecto::ui::windows
