// The 3D rail's cogwheel menu: canvas-only display settings for the 3D view. Nothing here
// edits the document or changes final renders.
#include "product_canvas.hpp"
#include "product_canvas_path_tracer.hpp"
#include "particle_viewport_menu.hpp"
#include "attribute_help.hpp"
#include "../numeric_field_factory.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

// Path Tracer preview quality: a sample limit and a resolution, both for this canvas only.
void populate_path_tracer_preview_menu(QMenu& menu, PathTracerController& tracer) {
  auto* body = new QWidget(&menu);
  body->setMinimumWidth(280);
  auto* layout = new QFormLayout(body);
  layout->setContentsMargins(12, 12, 12, 12);

  NumericFieldSpec spec;
  spec.object_name = QStringLiteral("PathTracerPreviewSamples");
  spec.minimum = 0;
  spec.maximum = 4096;
  spec.decimals = 0;
  spec.special_value_text = QStringLiteral("3D Layer setting");
  auto* samples = make_numeric_field(QStringLiteral("Preview Samples"), 0, spec, body);
  samples->setObjectName(QStringLiteral("PathTracerPreviewSamplesRow"));
  samples->editor()->setValue(double(tracer.preview().sample_limit));
  bind_attribute_help(samples, QStringLiteral("canvas.path_tracer.preview_samples"));
  layout->addRow(samples);

  auto* resolution = new QComboBox(body);
  resolution->setObjectName(QStringLiteral("PathTracerPreviewResolution"));
  resolution->setAccessibleName(QStringLiteral("Preview Resolution"));
  resolution->addItems({QStringLiteral("Full"), QStringLiteral("Half"), QStringLiteral("Quarter")});
  const auto divisor = tracer.preview().resolution_divisor;
  resolution->setCurrentIndex(divisor >= 4 ? 2 : divisor >= 2 ? 1 : 0);
  bind_attribute_help(resolution, QStringLiteral("canvas.path_tracer.preview_resolution"));
  layout->addRow(QStringLiteral("Preview Resolution"), resolution);

  QObject::connect(samples->editor(), &QDoubleSpinBox::valueChanged, &menu, [&tracer](double value) {
    auto preview = tracer.preview();
    preview.sample_limit = unsigned(std::lround(std::max(0.0, value)));
    tracer.set_preview(preview);
  });
  QObject::connect(resolution, &QComboBox::currentIndexChanged, &menu, [&tracer](int index) {
    auto preview = tracer.preview();
    preview.resolution_divisor = 1u << unsigned(std::clamp(index, 0, 2));
    tracer.set_preview(preview);
  });

  menu.setToolTipsVisible(true);
  menu.menuAction()->setToolTip(attribute_help_text(samples));
  auto* action = new QWidgetAction(&menu);
  action->setDefaultWidget(body);
  menu.addAction(action);
}

}  // namespace

void ProductCanvas::show_view_settings_menu(QPointF pointer) {
  auto* menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("CanvasViewSettingsMenu"));
  menu->setAttribute(Qt::WA_DeleteOnClose);

  auto* particle_display = menu->addMenu(QStringLiteral("3D Particle Display"));
  particle_display->setObjectName(QStringLiteral("CanvasParticleDisplayMenu"));
  populate_particle_viewport_menu(*particle_display, *this);

  if (path_tracer_ && PathTracerController::supported()) {
    auto* path_tracer = menu->addMenu(QStringLiteral("Path Tracer Preview"));
    path_tracer->setObjectName(QStringLiteral("CanvasPathTracerPreviewMenu"));
    populate_path_tracer_preview_menu(*path_tracer, *path_tracer_);
  }

  menu->popup(mapToGlobal(pointer.toPoint()));
}

}  // namespace vecto::ui::windows
