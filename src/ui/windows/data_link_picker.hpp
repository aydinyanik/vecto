#pragma once
// Link to Data Source (docs/features/data-sources.md 8.1, 8.2): the field menu entry and its
// picker, modeled on the Link to Track controls. The picker offers Browse… and the document's
// sources, the Column Title, Row by Index or Row by Key, the table preview (a click sets the
// column and row), Remap for Number targets and One row per object for several objects. Link
// commits in one undo step; Escape closes without one. Fixed Row off (9.8) adds a Data Source
// Field by route instead, also in one undo step.
#include "vecto/core/data_link.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QFrame>

#include <functional>
#include <memory>
#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;

namespace vecto::ui {
class NumericField;
}

namespace vecto::ui::windows {
class DataTableView;
class MenuButton;

// The targets of `addresses` a data link can drive and no link drives yet.
[[nodiscard]] std::vector<core::DataLinkRequest> data_link_requests(const core::Document&,
    const std::vector<core::AnimationPropertyAddress>& addresses);
// Adds Link to Data Source for `targets` (nothing when empty). `linked` runs after a link.
void add_data_link_action(QMenu& menu, core::EditorServices& editor, std::vector<core::DataLinkRequest> targets,
                          QWidget* field, bool enabled, std::function<void()> changed, std::function<void(QString)> failed,
                          std::function<void()> linked);

// Opens the picker at `anchor` for the same targets, for controls with a button of their own.
void show_data_link_picker(core::EditorServices& editor, std::vector<core::DataLinkRequest> targets, QWidget& anchor,
                           std::function<void()> changed, std::function<void(QString)> failed, std::function<void()> linked);

class DataLinkPicker final : public QFrame {
 public:
  DataLinkPicker(core::EditorServices& editor, QWidget* parent);
  ~DataLinkPicker() override;
  void showFor(QWidget& anchor, std::vector<core::DataLinkRequest> targets);
  std::function<void()> changed;
  std::function<void(QString)> failed;
  std::function<void()> linked;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void browse();
  // Paste URL (4.2, 4.3): an address or a Google Sheets link, read on a worker.
  void paste_url();
  // Makes a newly added (or reused) source the picked one.
  void use_source(const core::Uuid& source);
  void refresh();
  void link();
  void pick_cell(std::size_t row, std::size_t column);
  void place(QWidget& anchor);
  [[nodiscard]] const core::DataTable* table() const;
  // The values of the picked JSON source as a Path and Value table, built when first shown.
  [[nodiscard]] const std::shared_ptr<const core::DataTable>& values();

  core::EditorServices& editor_;
  std::vector<core::DataLinkRequest> targets_;
  core::DataLinkTargetKind kind_{core::DataLinkTargetKind::number};
  core::DataLinkSettings settings_;
  MenuButton* source_{};
  QPushButton* browse_{};
  QPushButton* paste_{};
  QLabel* summary_{};
  QWidget* column_label_{};
  MenuButton* column_{};
  MenuButton* row_by_{};
  ui::NumericField* row_{};
  QWidget* row_label_{};
  QWidget* key_label_{};
  QWidget* key_row_{};
  MenuButton* key_column_{};
  QLineEdit* key_{};
  // Row by Path (JSON): the path, picked from a list of the document's values.
  QWidget* path_label_{};
  QLineEdit* path_{};
  std::shared_ptr<const core::DataTable> values_;
  std::shared_ptr<const core::DataTable> values_of_;
  QLabel* warning_{};
  DataTableView* table_{};
  QCheckBox* remap_{};
  QCheckBox* per_object_{};
  QCheckBox* fixed_row_{};
  QPushButton* link_{};
  QLabel* status_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
