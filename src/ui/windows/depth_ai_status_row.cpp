#include "depth_ai_status_row.hpp"
#include "depth_ai_models.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
namespace {
struct RowState final {
  QString text;
  bool settled{};  // Nothing will change until the document or the installed models do.
};

RowState status_text(core::EditorServices& editor, const core::Uuid& id) {
  const auto& document = editor.session.document();
  const auto* field = document.find_field(id);
  const auto* image = field && field->image_reference ? document.raster.find_image(*field->image_reference) : nullptr;
  if (!image) return {QStringLiteral("Choose an image or video as the source."), true};
  if (!core::depth_ai_model_installed(field->depth_ai_model)) {
    return {QStringLiteral("This model is not installed. Install it to read depth."), false};
  }
  const auto key = core::depth_ai_analysis_key(*image, field->depth_ai_model);
  const auto analysis = image->video ? core::request_depth_ai_analysis(image->video_source, key)
                                     : core::request_depth_ai_analysis(editor.frame.image_pixels(*image), key);
  if (!analysis) return {QStringLiteral("Waiting for the source to open."), false};
  const auto status = analysis->status();
  if (!status.error.empty()) return {QString::fromStdString(status.error), true};
  const auto megabytes = QString::number(double(analysis->stored_bytes()) / (1024. * 1024.), 'f', 1);
  if (status.complete) {
    return {image->video ? QStringLiteral("Analyzed %1 frames · %2 MB").arg(status.analyzed).arg(megabytes)
                         : QStringLiteral("Analyzed · %1 MB").arg(megabytes),
            true};
  }
  if (!status.waiting.empty()) return {QStringLiteral("Waiting for %1…").arg(QString::fromStdString(status.waiting)), false};
  const auto device = status.device.empty() ? QStringLiteral("Starting") : QStringLiteral("On %1").arg(QString::fromStdString(status.device));
  return {QStringLiteral("Analyzing… %1 / %2 frames · %3").arg(status.analyzed).arg(status.total).arg(device), false};
}
} // namespace

void add_depth_ai_status_row(QFormLayout& form, core::EditorServices& editor, const core::Uuid& field) {
  auto* container = new QWidget(form.parentWidget());
  auto* layout = new QVBoxLayout(container);
  layout->setContentsMargins(0, 0, 0, 0);

  auto* label = new QLabel(container);
  label->setObjectName(QStringLiteral("DepthAiStatus"));
  label->setWordWrap(true);
  label->setToolTip(QStringLiteral("Background depth analysis of the source. It runs once per source and model, and the result is "
                                   "cached. Frames still being analyzed have no depth yet."));
  layout->addWidget(label);

  auto* manage = new QPushButton(QStringLiteral("Manage Models…"), container);
  manage->setObjectName(QStringLiteral("DepthAiManageModels"));
  manage->setToolTip(QStringLiteral("Install or remove depth models. Models are optional downloads and are not part of Vecto."));
  QObject::connect(manage, &QPushButton::clicked, container, [container] { show_depth_ai_models_dialog(container); });
  layout->addWidget(manage);

  auto* timer = new QTimer(label);
  timer->setInterval(250);
  const auto update = [label = QPointer<QLabel>(label), timer, &editor, field] {
    if (!label) return;
    const auto state = status_text(editor, field);
    label->setText(state.text);
    if (state.settled) timer->stop();
  };
  QObject::connect(timer, &QTimer::timeout, label, update);
  QObject::connect(manage, &QPushButton::clicked, label, [timer] { timer->start(); });
  update();
  timer->start();
  form.addRow(QStringLiteral("Status"), container);
}
} // namespace vecto::ui::windows
