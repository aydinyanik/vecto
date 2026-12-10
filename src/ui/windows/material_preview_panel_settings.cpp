// The 3D Preview panel's saved view (docs/features/procedural-materials.md, section 10): the
// shown Material, Mesh, Display, Environment, Tiling, Dicing Rate, Renderer and the
// camera are file view metadata (DocumentViewSettings), restored when the file is opened or its
// project tab is shown again, and stored after each change. They never enter undo history.
#include "material_preview_panel.hpp"

#include "material_preview_view.hpp"
#include "../numeric_field.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>

#include <algorithm>
#include <filesystem>
#include <string>

namespace vecto::ui::windows {

namespace {

const std::string kPathTracer = "path_tracer";

std::string utf8(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return {text.begin(), text.end()};
}

}  // namespace

void MaterialPreviewPanel::restore_settings() {
  restored_session_ = editor_.session.document_session_generation();
  const auto settings = editor_.session.material_preview_view_settings().value_or(core::MaterialPreviewViewSettings{});
  restoring_ = true;

  // The shown Material, while it still is one.
  material_.reset();
  if (!settings.material.empty()) {
    const core::Uuid id{settings.material};
    if (core::is_material(editor_.session.displayed_document(), id)) material_ = id;
  }

  if (settings.mesh == "file" && !settings.mesh_file.empty())
    models_.show_file(std::filesystem::path(std::u8string(settings.mesh_file.begin(), settings.mesh_file.end())));
  refresh_mesh_choices();
  {
    const QSignalBlocker block(mesh_);
    const auto index = mesh_->findData(QString::fromStdString(settings.mesh));
    mesh_->setCurrentIndex(index >= 0 ? index : kDefaultMesh);
  }
  mesh_choice_ = mesh_->currentData().toString();

  // The Material's channels are listed again before the saved choice is found among them.
  {
    const QSignalBlocker block(display_);
    display_->clear();
    display_->addItem(QStringLiteral("Lit"));
  }
  display_choices_.clear();
  refresh_display_choices();
  {
    const QSignalBlocker block(display_);
    display_->setCurrentIndex(std::max(0, display_->findText(QString::fromStdString(settings.display))));
  }

  {
    const QSignalBlocker block(environment_);
    const auto index = environment_->findText(QString::fromStdString(settings.environment));
    environment_->setCurrentIndex(index >= 0 ? index : kDefaultEnvironment);
  }
  const auto set_number = [](NumericField* field, double value) {
    const QSignalBlocker block(field->editor());
    field->editor()->setValue(value);
  };
  set_number(tiling_, settings.tiling);
  set_number(dicing_rate_, settings.dicing_rate);
  // Switching the renderer runs its handler, which hands the textures to the new renderer.
  renderer_->setCurrentIndex(settings.renderer == kPathTracer && MaterialPreviewView::path_tracer_supported() ? 1 : 0);

  MaterialPreviewView::Orbit orbit;
  orbit.yaw = settings.yaw;
  orbit.elevation = settings.elevation;
  orbit.distance = settings.distance;
  orbit.target = settings.target;
  orbit.environment = settings.environment_angle;
  view_->set_orbit(orbit);

  restoring_ = false;
  clear_channels();
  rebuild_frame();
}

void MaterialPreviewPanel::store_settings() {
  if (restoring_ || !editor_.session.document_open() ||
      restored_session_ != editor_.session.document_session_generation())
    return;
  core::MaterialPreviewViewSettings settings;
  if (material_) settings.material = material_->text();
  settings.mesh = mesh_choice_.toStdString();
  if (settings.mesh == "file") settings.mesh_file = utf8(models_.file());
  settings.display = display_->currentText().toStdString();
  settings.environment = environment_->currentText().toStdString();
  settings.renderer = renderer_->currentIndex() == 1 ? kPathTracer : std::string("filament");
  settings.tiling = tiling_->editor()->value();
  settings.dicing_rate = dicing_rate_->editor()->value();
  const auto& orbit = view_->orbit();
  settings.yaw = orbit.yaw;
  settings.elevation = orbit.elevation;
  settings.distance = orbit.distance;
  settings.target = orbit.target;
  settings.environment_angle = orbit.environment;
  const auto& saved = editor_.session.material_preview_view_settings();
  if (saved && *saved == settings) return;
  editor_.session.set_material_preview_view_settings(std::move(settings));
}

}  // namespace vecto::ui::windows
