#pragma once
#include "reference_jobs.hpp"
#include "reference_path_field.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/references.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtGui/QPixmap>
#include <QtWidgets/QWidget>
#include <set>
#include <string>

class QCheckBox;
class QHideEvent;
class QShowEvent;
class QAction;
class QComboBox;
class QLabel;
class QToolButton;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;
namespace vecto::ui::windows {
class DataSourcePanel;
class DataSourceWatcher;
class FileThumbnails;
class ReferencePreview;
class ReferenceTree;
struct ReferencePreviewInput;
class ReferencesPanel final : public QWidget {
 public:
  ReferencesPanel(core::EditorServices&, std::function<void()> changed, std::function<void()> reveal, QWidget* parent = nullptr);
  void refresh();
  void relink_uses(std::vector<core::ReferenceUse>, const QString& path);
  void prepare(std::vector<core::ReferencePathEdit>, QString label);
 protected:
  void showEvent(QShowEvent*) override;
  void hideEvent(QHideEvent*) override;

 private:
  enum class Task { idle, scan, restore, relink, find, collect };
  void rebuild();
  void folder_menu(QMenu&);
  void create_folder();
  void remove_folders();
  void rename_folder(QTreeWidgetItem*);
  void color_folders(std::uint32_t);
  bool move_rows(const QList<QTreeWidgetItem*>&, QTreeWidgetItem* parent, int index);
  bool organize(core::ReferenceOrganization, const char* label);
  core::ReferenceOrganization tree_organization() const;
  QList<QTreeWidgetItem*> selected_folders() const;
  void filter();
  void update_selection();
  void update_health();
  void poll();
  void idle_work();
  void start(Task, ReferenceJob::Work, QString message);
  void browse();
  void reload(bool changed_only);
  void path_mode(bool relative);
  void remap();
  void find_missing();
  void choose_matches(std::vector<ReferenceMatch>);
  void collect();
  void replace_font();
  void menu(const QPoint& global_position);
  void show_users(bool reveal);
  void copy_path(bool resolved);
  void reveal_file();
  std::vector<core::ReferenceUse> selected_uses() const;
  std::vector<core::ExternalReference> selected_sources() const;
  const core::ExternalReference* reference(const core::ReferenceUse&) const;
  ReferenceFontResources fonts() const;
  void message(const QString&);
  ReferencePreviewInput preview_input(std::size_t) const;
  // Data Sources (docs/features/data-sources.md 5, 7), in reference_data_sources.cpp.
  void add_data_file();
  // Paste URL (4.2, 4.3): an http(s) address or a Google Sheets link becomes a source.
  void paste_data_url();
  // Collect to CSV (5): saves a URL source's data as a file and relinks the source to it.
  void collect_data_csv();
  // Relink to a web address typed in the path field; false when `path` is not one.
  bool relink_data_url(const std::vector<core::ReferenceUse>& uses, const QString& path);
  void remove_data_sources();
  void data_menu(QMenu&, const std::function<QAction*(const QString&, const char*, bool, std::function<void()>)>& add);
  [[nodiscard]] std::vector<core::Uuid> selected_data_sources() const;
  // Moves the Data Source relinks out of `edits` and applies them (one undo step, then a reload).
  bool prepare_data(std::vector<core::ReferencePathEdit>& edits, const QString& label);
  void add_data_readers(QTreeWidgetItem* item, const core::ExternalReference& row);
  // "Missing files (n)" under a Data Source: names in its cells that cannot be shown (6.4).
  void update_missing_images(QTreeWidgetItem* item, const core::ExternalReference& row);
  void update_data_rows();
  void open_data_preview(std::size_t row, QPoint position);
  void select_reader(QTreeWidgetItem* item);
  [[nodiscard]] bool data_changed_on_disk(const core::Uuid&) const;
  [[nodiscard]] QPixmap data_thumbnail(int side) const;
  FileThumbnails* thumbnails_{};
  DataSourceWatcher* data_watcher_{};
  DataSourcePanel* data_panel_{};
  ReferencePreview* preview_{};
  std::shared_ptr<const core::Document> thumbnail_document_;
  core::EditorServices& editor_;
  std::function<void()> changed_, reveal_;
  QLineEdit* search_{};
  QComboBox *types_{}, *states_{}, *scope_{}, *view_{};
  QCheckBox* selection_only_{};
  ReferenceTree* tree_{};
  ReferencePathField* path_{};
  QLabel *status_{}, *details_{};
  QToolButton *actions_{}, *cancel_{};
  QTimer timer_;  // polls the background job; runs only while a task is active
  QTimer scan_timer_;  // single shot: the next periodic health scan while visible
  QElapsedTimer clock_;
  qint64 scan_after_{};
  core::Uuid document_;
  std::uint64_t revision_{~std::uint64_t{}}, session_{}, job_session_{}, job_revision_{};
  std::filesystem::path document_path_;
  std::vector<core::Uuid> selection_;
  std::vector<core::ReferenceUse> find_scope_;
  std::vector<core::ExternalReference> rows_;
  core::ReferenceOrganization saved_organization_, organization_;
  ReferenceHealthMap health_;
  // Data rows whose data changed while a check ran: its result compared the file with older data.
  std::set<std::string> outdated_health_;
  std::set<std::string> attempted_fonts_;
  ReferenceJob job_;
  Task task_{Task::idle};
  struct Pending { Task task; ReferenceJob::Work work; QString label; std::uint64_t session, revision; };
  std::optional<Pending> pending_;
  QString job_label_;
  bool updating_{}, force_rebuild_{};
};
} // namespace vecto::ui::windows
