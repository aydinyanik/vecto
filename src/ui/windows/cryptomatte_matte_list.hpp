#pragma once
// The Mask page's Matte List for Cryptomatte Masks: every object of their layer as a tree
// of its name path (Null › Bowl), checked when matted, with a search filter and the pipette
// that starts canvas picking (Mask mode).

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace vecto::core { struct CryptomatteData; }

namespace vecto::ui::windows {

// The path of a layer object name for the tree: "/a/b" splits at slashes; otherwise a
// "file.c4d:" prefix stays one segment and the rest splits at dots.
[[nodiscard]] std::vector<std::string> cryptomatte_name_path(const std::string& name);

class CryptomatteMatteList final : public QWidget {
 public:
  CryptomatteMatteList(core::EditorServices& editor, std::function<void()> changed,
                       std::function<void(QString)> failed, QWidget* parent = nullptr);
  // Shows the list when every Mask in `masks` uses the Cryptomatte interpretation.
  void refresh(const std::vector<core::Uuid>& masks);

 private:
  void rebuild(const core::CryptomatteData& layer);
  void update_checks(const core::CryptomatteData& layer);
  void filter();
  void toggled(QTreeWidgetItem* item);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> masks_;
  std::shared_ptr<const core::CryptomatteData> layer_;
  QLineEdit* search_{};
  QToolButton* pick_{};
  QTreeWidget* tree_{};
  QLabel* status_{};
  QTimer* retry_{};
};

}  // namespace vecto::ui::windows
