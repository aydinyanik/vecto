// The 3D Preview panel's Mesh choice (docs/features/procedural-materials.md, section 10,
// MAT-007b): the built-in meshes, the document's glTF objects (kept current as they are added,
// renamed or deleted) and a GLB or glTF file. View state only: the choice, and a chosen file's
// path, are saved with the file as view metadata.
#include "material_preview_panel.hpp"

#include "file_browser_dialog.hpp"
#include "material_preview_view.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_material.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

#include <algorithm>
#include <array>

namespace vecto::ui::windows {

namespace {

// The Mesh items' data: "builtin:<index>", "object:<uuid>", the file and the file dialog.
const QString kBuiltin = QStringLiteral("builtin:");
const QString kObject = QStringLiteral("object:");
const QString kFile = QStringLiteral("file");
const QString kBrowse = QStringLiteral("browse");

constexpr std::array kMeshes{MaterialPreviewMesh::plane, MaterialPreviewMesh::cube, MaterialPreviewMesh::sphere,
                             MaterialPreviewMesh::cylinder};

const std::array kMeshNames{QStringLiteral("Plane"), QStringLiteral("Cube"), QStringLiteral("Sphere"),
                             QStringLiteral("Cylinder")};

QString builtin(int index) { return kBuiltin + QString::number(index); }

QString file_label(const std::filesystem::path& file) {
  return QString::fromStdU16String(file.filename().u16string());
}

}  // namespace

void MaterialPreviewPanel::refresh_mesh_choices() {
  std::vector<MaterialPreviewDocumentModel> models;
  if (editor_.session.document_open())
    models = material_preview_document_models(editor_.session.displayed_document());
  const auto& file = models_.file();
  const auto file_item = mesh_->findData(kFile);
  const bool file_current =
      file.empty() ? file_item < 0 : file_item >= 0 && mesh_->itemText(file_item) == file_label(file);
  if (mesh_->findData(kBrowse) < 0 || models != document_models_ || !file_current) {
    document_models_ = std::move(models);
    auto current = mesh_->currentData().toString();
    if (current.isEmpty()) current = builtin(std::max(0, mesh_->currentIndex()));
    const QSignalBlocker block(mesh_);
    mesh_->clear();
    for (int index = 0; index < int(kMeshNames.size()); ++index)
      mesh_->addItem(kMeshNames[std::size_t(index)], builtin(index));
    for (const auto& model : document_models_)
      mesh_->addItem(QString::fromStdString(model.name), kObject + QString::fromStdString(model.object.text()));
    if (!file.empty()) mesh_->addItem(file_label(file), kFile);
    mesh_->addItem(QStringLiteral("GLB File…"), kBrowse);
    // A deleted object falls back to the Sphere.
    const auto index = mesh_->findData(current);
    mesh_->setCurrentIndex(index >= 0 ? index : kDefaultMesh);
  }
  if (mesh_choice_.isEmpty()) mesh_choice_ = mesh_->currentData().toString();
  bool changed = mesh_->currentData().toString() != mesh_choice_;
  mesh_choice_ = mesh_->currentData().toString();
  // A chosen object's source can arrive or be reloaded after it was chosen.
  if (mesh_choice_.startsWith(kObject) && editor_.session.document_open()) {
    const core::Uuid object{mesh_choice_.mid(kObject.size()).toStdString()};
    models_.show_object(editor_.session.displayed_document(), object);
  }
  changed = models_.collect() || changed;
  if (changed && view_) rebuild_frame();
}

void MaterialPreviewPanel::mesh_chosen() {
  if (mesh_->currentData().toString() == kBrowse) {
    {
      // The dialog entry is an action: the Mesh stays on its choice unless a file is chosen.
      const QSignalBlocker block(mesh_);
      mesh_->setCurrentIndex(std::max(0, mesh_->findData(mesh_choice_)));
    }
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::open,
                                              .title = QStringLiteral("Show a glTF model in the 3D Preview"),
                                              .filters = QStringLiteral("glTF models (*.glb *.gltf)")});
    if (path.isEmpty()) return;
    models_.show_file(std::filesystem::path(path.toStdU16String()));
    refresh_mesh_choices();
    const QSignalBlocker block(mesh_);
    mesh_->setCurrentIndex(mesh_->findData(kFile));
  }
  mesh_choice_ = mesh_->currentData().toString();
  rebuild_frame();
}

MaterialPreviewPanel::Shape MaterialPreviewPanel::preview_shape() {
  const auto note = [this](const QString& text) {
    model_message_->setText(text);
    model_message_->setVisible(!text.isEmpty());
  };
  const auto model_shape = [&](const MaterialPreviewModel* model, bool loading, const std::string& error) {
    if (loading) note(QStringLiteral("Loading the model…"));
    else if (!error.empty()) note(QString::fromStdString(error));
    else if (model && !model->has_uvs)
      note(QStringLiteral("This model has no texture coordinates: the Material's textures cannot map onto it."));
    else note({});
    // Models are double-sided: their own materials, which could say otherwise, are replaced.
    return model ? Shape{model->source, true} : Shape{};
  };
  if (mesh_choice_ == kFile) return model_shape(models_.file_model(), models_.file_loading(), models_.file_error());
  if (mesh_choice_.startsWith(kObject)) {
    const core::Uuid object{mesh_choice_.mid(kObject.size()).toStdString()};
    if (!models_.show_object(editor_.session.displayed_document(), object)) {
      note(QStringLiteral("The model is not loaded yet."));
      return {};
    }
    return model_shape(models_.object_model(), models_.object_loading(), models_.object_error());
  }
  note({});
  const auto index = mesh_choice_.startsWith(kBuiltin) ? mesh_choice_.mid(kBuiltin.size()).toInt() : kDefaultMesh;
  const auto mesh_index = std::size_t(std::clamp(index, 0, int(kMeshes.size()) - 1));
  const auto mesh = kMeshes[mesh_index];
  const bool plane = mesh == MaterialPreviewMesh::plane;
  // One source per mesh kind, kept: a new source would restart the renderer. Dense enough for
  // the Height channel to displace detail (about 8 texels of a 1024 px channel per quad).
  if (!meshes_[mesh_index])
    meshes_[mesh_index] = material_preview_source(mesh, 256, 128, 128);
  return {meshes_[mesh_index], plane};
}

}  // namespace vecto::ui::windows
