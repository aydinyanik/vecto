#pragma once
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>
class QLineEdit;
class QVBoxLayout;
class QPushButton;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// Structural list editor: empty newly added rows are drafts until a rule is entered.
class SelectionRuleList final : public QWidget {
 public:
  SelectionRuleList(core::EditorServices&, const char* property, std::function<void()> changed,
      std::function<void(QString)> failed, QWidget* parent);
  std::function<void()> edited, committed, canceled;
  QString text() const;
  void setText(const QString&, bool mixed);
  bool isModified() const { return modified_; }
  void setModified(bool value);
 protected:
  bool eventFilter(QObject*, QEvent*) override;
 private:
  void addRow(const QString&);
  void removeRow(QLineEdit*);
  core::EditorServices& editor_;
  const char* property_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* rows_layout_{};
  QPushButton* add_{};
  std::vector<QLineEdit*> rows_;
  bool modified_{};
};
}
