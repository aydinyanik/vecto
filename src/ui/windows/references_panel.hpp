#pragma once
#include "reference_jobs.hpp"
#include "reference_path_field.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/references.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

class QCheckBox;
class QHideEvent;
class QShowEvent;
class QComboBox;
class QLabel;
class QToolButton;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;
namespace vecto::ui::windows {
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
  FileThumbnails* thumbnails_{};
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
  std::set<std::string> attempted_fonts_;
  ReferenceJob job_;
  Task task_{Task::idle};
  struct Pending { Task task; ReferenceJob::Work work; QString label; std::uint64_t session, revision; };
  std::optional<Pending> pending_;
  QString job_label_;
  bool updating_{}, force_rebuild_{};
};
} // namespace vecto::ui::windows
