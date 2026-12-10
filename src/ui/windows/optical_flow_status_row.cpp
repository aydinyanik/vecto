#include "optical_flow_status_row.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "vecto/core/optical_flow_estimation.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
namespace vecto::ui::windows {
namespace {
QString status_text(core::EditorServices& editor, const core::Uuid& id, bool& running) {
  running = false;
  const auto& document = editor.session.document();
  const auto* field = document.find_field(id);
  const auto* image = field && field->image_reference ? document.raster.find_image(*field->image_reference) : nullptr;
  if (!image || !image->video) return QStringLiteral("Choose a video as the source.");
  if (!core::optical_flow_available()) return QStringLiteral("Optical flow analysis is unavailable in this build.");
  const auto analysis = core::request_optical_flow_analysis(image->video_source,
      core::optical_flow_analysis_key(*image, field->optical_flow_analysis, core::optical_flow_needs_accumulation(document, *field)));
  if (!analysis) return QStringLiteral("Waiting for the video to open.");
  const auto status = analysis->status();
  if (!status.error.empty()) return QString::fromStdString(status.error);
  const auto megabytes = QString::number(double(analysis->stored_bytes()) / (1024. * 1024.), 'f', 1);
  if (status.complete) return QStringLiteral("Analyzed %1 frames · %2 MB").arg(status.analyzed).arg(megabytes);
  running = true;
  return QStringLiteral("Analyzing… %1 / %2 frames · %3 MB").arg(status.analyzed).arg(status.total).arg(megabytes);
}
} // namespace
void add_optical_flow_status_row(QFormLayout& form, core::EditorServices& editor, const core::Uuid& field) {
  auto* label = new QLabel(form.parentWidget());
  label->setObjectName(QStringLiteral("OpticalFlowStatus"));
  label->setWordWrap(true);
  label->setToolTip(QStringLiteral("Background analysis of the source video. Fields read finished frames; frames "
                                   "that are still being analyzed have no movement yet."));
  auto* timer = new QTimer(label);
  timer->setInterval(250);
  const auto update = [label = QPointer<QLabel>(label), timer, &editor, field] {
    if (!label) return;
    bool running{};
    label->setText(status_text(editor, field, running));
    if (!running) timer->stop();
  };
  QObject::connect(timer, &QTimer::timeout, label, update);
  update();
  if (label->text().startsWith(QStringLiteral("Analyzing"))) timer->start();
  form.addRow(QStringLiteral("Status"), label);
}
} // namespace vecto::ui::windows
