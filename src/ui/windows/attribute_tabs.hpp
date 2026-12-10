#pragma once
// The Inspector's subtabs (Object | Physics | ...), shared by every panel that shows its
// pages the same way, so they look and behave exactly alike in every theme.
#include <QtWidgets/QTabWidget>

namespace vecto::ui::windows {

class AttributeTabs final : public QTabWidget {
 public:
  explicit AttributeTabs(QWidget* parent = nullptr);
};

}  // namespace vecto::ui::windows
