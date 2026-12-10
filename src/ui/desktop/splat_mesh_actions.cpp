#include "splat_mesh_actions.hpp"

#include "../windows/attribute_help.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include "vecto/core/surface_reconstruction.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

SplatMeshActions::SplatMeshActions(vecto::core::EditorServices& editor, std::function<void(QString)> failed,
                                   std::function<void()> changed, QWidget* parent)
    : QWidget(parent), editor_(editor), failed_(std::move(failed)), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("SplatMeshActions"));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);
  const auto button = [this, row](const QString& label, const QString& help) {
    auto* control = new QPushButton(label, this);
    control->setObjectName(help);
    control->setAccessibleName(label);
    vecto::ui::windows::bind_attribute_help(control, help, {}, label);
    row->addWidget(control);
    return control;
  };
  mesh_selected_ = button(QStringLiteral("Mesh Selected"), QStringLiteral("splat.points.mesh_selected"));
  mesh_all_ = button(QStringLiteral("Mesh All"), QStringLiteral("splat.points.mesh_all"));
  stop_ = button(QStringLiteral("Stop Mesh"), QStringLiteral("splat.points.mesh_stop"));
  connect(mesh_selected_, &QPushButton::clicked, this, [this] { start(false); });
  connect(mesh_all_, &QPushButton::clicked, this, [this] { start(true); });
  connect(stop_, &QPushButton::clicked, this, [this] {
    editor_.splat_points.stop_mesh();
    refresh();
    if (changed_) changed_();
  });
  refresh();
}

std::optional<vecto::core::Uuid> SplatMeshActions::target(const vecto::core::EditorServices& editor) {
  const auto& selection = editor.session.selection();
  if (!selection.primary || selection.ordered.size() != 1) return std::nullopt;
  const auto* image = editor.session.document().raster.find_image(*selection.primary);
  if (!image || !image->splat) return std::nullopt;
  return selection.primary;
}

void SplatMeshActions::start(bool all) {
  const auto owner = target(editor_);
  if (!owner) return;
  const auto result = editor_.splat_points.mesh(*owner, all);
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  refresh();
  if (changed_) changed_();
}

void SplatMeshActions::refresh() {
  const auto owner = target(editor_);
  const bool available = vecto::core::surface_reconstruction_available();
  const bool running = editor_.splat_points.meshing();
  mesh_selected_->setVisible(!running);
  mesh_all_->setVisible(!running);
  stop_->setVisible(running);
  mesh_selected_->setEnabled(available && owner && !editor_.splat_points.selected(*owner).empty());
  mesh_all_->setEnabled(available && owner.has_value());
}

}  // namespace vecto_desktop
