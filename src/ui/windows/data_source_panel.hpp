#pragma once
// The Data Source page of the reference preview popup (docs/features/data-sources.md 5, 7):
// the source options (First row is header, Delimiter, Encoding, Decimal with the detected value
// marked), Reload and the Reload mode, the poll time of URL sources, a status line with the latest warning, and
// the table grid. Each option edit is one undo step; a reload is not.
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document_value_types.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QLabel;
class QPushButton;

namespace vecto::ui {
class NumericField;
}

namespace vecto::ui::windows {
class DataTableView;
class MenuButton;
class ReferencePathEdit;

class DataSourcePanel final : public QWidget {
 public:
  DataSourcePanel(core::EditorServices& editor, std::function<void()> changed, QWidget* parent = nullptr);
  void setSource(const core::Uuid& source);
  [[nodiscard]] const core::Uuid& source() const noexcept { return source_; }
  // Rereads the record and the runtime table; cheap when nothing changed.
  void refresh();
  // Reload requests go to the owner (the References panel's watcher reads on a worker).
  std::function<void(const core::Uuid&)> reload;
  // Whether the file differs from the loaded data (Manual mode): shows "File changed — Reload".
  std::function<bool(const core::Uuid&)> file_changed;

 private:
  void browse_files_folder();
  void edit_files_folder(const QString& folder);
  void edit(const core::DataSourceEdit& change);
  struct Detected {
    std::string digest;
    int delimiter{-1}, encoding{-1}, decimal{-1};
    // JSON (4.5): the lists a Records path can select, and the one a new source would use.
    std::vector<core::DataJsonArray> lists;
    std::string records;
  };
  void detect();
  void fill_records(const core::DataSourceIntent& record);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  core::Uuid source_;
  QCheckBox* header_{};
  MenuButton* delimiter_{};
  MenuButton* encoding_{};
  MenuButton* decimal_{};
  MenuButton* mode_{};
  // JSON sources show Records in place of the text options.
  std::vector<QWidget*> text_options_;
  QLabel* records_label_{};
  MenuButton* records_{};
  QCheckBox* hold_{};  // Hold (7.1).
  QPushButton* reload_button_{};
  QLabel* poll_label_{};
  ui::NumericField* poll_{};
  // Files Folder (6.4): where relative file names in cells start.
  ReferencePathEdit* files_folder_{};
  QLabel* status_{};
  DataTableView* table_{};
  Detected detected_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
