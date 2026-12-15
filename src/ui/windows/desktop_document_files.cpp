// VectoWindow's DocumentFiles: the File menu's save/new/open/close handlers and tab switching
// without their prompts, shared by those menu commands and the automation lifecycle API.
#include "desktop_window.hpp"
#include "../desktop/document_backup_service.hpp"
#include "vecto/core/document_codec.hpp"
#include <algorithm>

namespace vecto_desktop {

std::vector<DocumentFiles::Project> VectoWindow::open_projects() const {
  std::vector<Project> result;
  for (const auto& project : projects_->projects()) result.push_back({project.id, project.path, project.name, project.dirty});
  return result;
}

std::uint64_t VectoWindow::active_project() const {
  return projects_->projects().at(static_cast<std::size_t>(projects_->active())).id;
}

BackupScope VectoWindow::backup_scope(std::uint64_t project) const {
  const auto projects = projects_->projects();
  const auto found = std::ranges::find(projects, project, &ProjectController::Project::id);
  return vecto_desktop::backup_scope(*projects_, static_cast<int>(found - projects.begin()));
}

std::function<std::string()> VectoWindow::thumbnail_for_save(const std::filesystem::path& path) {
#ifdef VECTO_LINKED_IMAGES
  using vecto::ui::windows::DocumentThumbnails;
  if (!document_thumbnails_) document_thumbnails_ = std::make_unique<DocumentThumbnails>();
  return [thumbnails = document_thumbnails_.get(), capture = DocumentThumbnails::capture(editor_), path] {
    return thumbnails->render(capture, path);
  };
#else
  (void)path;
  return {};
#endif
}

vecto::core::ActionResult VectoWindow::write_save(const std::filesystem::path& path,
    const vecto::core::ProjectSaveSnapshot& snapshot, vecto::core::ProjectStorage storage,
    const std::function<std::string()>& thumbnail) {
  const auto png = thumbnail ? thumbnail() : std::string{};
  return vecto::core::DocumentCodec::write_atomic(path, snapshot.document, snapshot.view, storage, png);
}

QString VectoWindow::save_to(const QString& file, vecto::core::ProjectStorage storage) {
  // Same writer as File > Save, so API saves carry the Explorer thumbnail too.
  const std::filesystem::path path(file.toStdWString());
  const auto snapshot = editor_.session.prepare_save();
  auto result = write_save(path, snapshot, storage, thumbnail_for_save(path));
  if (result.ok) result = editor_.session.finish_save(path, snapshot);
  if (!result.ok) return QString::fromStdString(result.message);
  document_path_ = file;
  remember_recent_document(file);
  if (file_explorer_) file_explorer_->document_changed();
  sync_panels();
  return {};
}

QString VectoWindow::open_in_created_project(const QString& file, bool as_template, int previous) {
  const auto result = editor_.session.open(file.toStdWString(), as_template);
  if (!result.ok) {
    projects_->close(projects_->active(), false);
    projects_->activate(previous);
    return QString::fromStdString(result.message);
  }
  document_path_ = as_template ? QString{} : file;
  if (!as_template) remember_recent_document(file);
  if (file_explorer_) file_explorer_->document_changed();
#ifdef VECTO_LINKED_IMAGES
  attributes_panel_->image_controls()->reload_sources();
#endif
  canvas_->submit_scene();
  projects_->finish_open(previous);
  return {};
}

QString VectoWindow::open_project(const QString& file, bool as_template) {
  const int previous = projects_->active();
  if (!projects_->create()) return QStringLiteral("The project could not be created");
  return open_in_created_project(file, as_template, previous);
}

QString VectoWindow::new_project() {
  return projects_->create() ? QString{} : QStringLiteral("The project could not be created");
}

QString VectoWindow::activate_project(std::uint64_t id) {
  const auto projects = projects_->projects();
  for (std::size_t index = 0; index < projects.size(); ++index)
    if (projects[index].id == id)
      return projects_->activate(static_cast<int>(index)) ? QString{} : QStringLiteral("The project could not be activated");
  return QStringLiteral("The project is no longer open");
}

QString VectoWindow::close_project(std::uint64_t id) {
  const auto projects = projects_->projects();
  for (std::size_t index = 0; index < projects.size(); ++index)
    if (projects[index].id == id)
      return projects_->close(static_cast<int>(index), false) ? QString{} : QStringLiteral("The project could not be closed");
  return QStringLiteral("The project is no longer open");
}

}  // namespace vecto_desktop
