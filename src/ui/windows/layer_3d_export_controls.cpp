#include "layer_3d_export_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "file_browser_dialog.hpp"
#include "layer_3d_export_jobs.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}
std::optional<core::PropertyValue> export_default(std::string_view id) {
  auto value = core::layer_3d_export_value(core::Layer3DExportSettings{}, id);
  if (!value) return std::nullopt;
  return std::visit([](auto&& stored) -> core::PropertyValue { return stored; }, std::move(*value));
}
}  // namespace

std::optional<core::Uuid> layer_3d_export_target(const core::EditorServices& editor) {
  if (!editor.session.document_open()) return std::nullopt;
  const auto& document = editor.session.document();
  const auto& selection = editor.session.inspected_selection();
  for (const auto& id : selection.ordered)
    if (document.layers_3d.find(id)) return id;
  if (!selection.primary) return std::nullopt;
  for (std::optional<core::Uuid> at = selection.primary; at && !at->empty(); at = document.parent_of(*at))
    if (document.layers_3d.find(*at)) return *at;
  return std::nullopt;
}

QString run_layer_3d_export(core::EditorServices& editor, const core::Uuid& layer, QWidget* parent) {
  if (!layer_3d_export_available()) return QStringLiteral("Alembic export is not available in this build");
  if (Layer3DExportJobs::instance().status(layer).running) return QStringLiteral("This 3D Layer is already exporting");
  const auto& document = editor.session.document();
  auto name = QString::fromUtf8(document.name_of(layer).data(), qsizetype(document.name_of(layer).size()));
  if (name.isEmpty()) name = QStringLiteral("3D Layer");
  const auto file = run_file_browser(parent, {.mode = FileBrowserMode::save,
                                              .title = QStringLiteral("Export 3D Layer"),
                                              .filters = QStringLiteral("Alembic (*.abc)"),
                                              .suggested_name = name + QStringLiteral(".abc"),
                                              .confirm_overwrite = true});
  if (file.isEmpty()) return {};
  auto path = std::filesystem::path(file.toStdU16String());
  if (path.extension() != ".abc") path += ".abc";
  return Layer3DExportJobs::instance().start(editor, layer, path);
}

Layer3DExportControls::Layer3DExportControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("Layer3DExportField_"), .number_field = QStringLiteral("Layer3DExport_"),
             .check = QStringLiteral("Layer3DExport_"), .choice = QStringLiteral("Layer3DExport_"), .label = {},
             .stream = "Edit 3D Layer Export Setting", .color = "Edit 3D Layer Export Setting",
             .edit = "Edit 3D Layer Export Setting", .reset = "Reset 3D Layer Export Setting",
             .commit_before_key = true},
            [](std::string_view id) { return export_default(id); },
            [this] { changed_(); },
            [this] { changed_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("Layer3DExportControls"));
  setAccessibleName(QStringLiteral("3D Layer export settings"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  outer->addWidget(body_);

  auto* actions = new QWidget(this);
  auto* row = new QHBoxLayout(actions);
  row->setContentsMargins(4, 4, 4, 4);
  row->setSpacing(4);
  export_ = new QPushButton(QStringLiteral("Export 3D Layer…"), actions);
  export_->setObjectName(QStringLiteral("Layer3DExportButton"));
  export_->setToolTip(attribute_tooltip(export_->objectName()));
  cancel_ = new QPushButton(QStringLiteral("Cancel"), actions);
  cancel_->setObjectName(QStringLiteral("Layer3DExportCancel"));
  cancel_->setToolTip(attribute_tooltip(cancel_->objectName()));
  row->addWidget(export_, 1);
  row->addWidget(cancel_);
  outer->addWidget(actions);
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("Layer3DExportStatus"));
  status_->setToolTip(attribute_tooltip(status_->objectName()));
  status_->setWordWrap(true);
  status_->setContentsMargins(4, 0, 4, 4);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  outer->addWidget(status_);
  outer->addStretch(1);

  connect(export_, &QPushButton::clicked, this, [this] {
    const auto layer = layer_3d_export_target(editor_);
    if (!layer) return failed_(QStringLiteral("Select a 3D Layer"));
    if (const auto error = run_layer_3d_export(editor_, *layer, window()); !error.isEmpty()) failed_(error);
    update_status();
  });
  connect(cancel_, &QPushButton::clicked, this, [this] {
    if (const auto layer = layer_3d_export_target(editor_)) Layer3DExportJobs::instance().cancel(*layer);
    update_status();
  });
  poll_.setInterval(250);
  connect(&poll_, &QTimer::timeout, this, [this] {
    const auto generation = Layer3DExportJobs::instance().generation();
    if (generation != seen_generation_) update_status();
  });
  refresh();
}

void Layer3DExportControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  edit_.release();
  static constexpr std::array<std::string_view, 1> prefixes{core::kLayer3DExportPrefix};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  setVisible(!descriptors.empty());
  // First and Last Frame show only for a Custom range: the range is structural.
  std::vector<std::string> structure;
  for (const auto& descriptor : descriptors) {
    if (descriptor.id != core::kLayer3DExportRangeId) continue;
    const auto* range = descriptor.common_value && !descriptor.mixed
        ? std::get_if<std::string>(&*descriptor.common_value) : nullptr;
    structure.push_back(range ? *range : std::string("mixed"));
  }
  if (!refresh_.update(editor_, std::move(descriptors), std::move(structure), true)) rebuild_rows();
  update_status();
}

void Layer3DExportControls::rebuild_rows() {
  while (form_->rowCount() > 0) {
    const auto taken = form_->takeRow(form_->rowCount() - 1);
    for (auto* item : {taken.labelItem, taken.fieldItem}) {
      if (!item) continue;
      if (auto* widget = item->widget()) {
        widget->hide();
        widget->deleteLater();
      }
      delete item;
    }
  }
  const auto range = refresh_.value(core::kLayer3DExportRangeId);
  const auto* range_name = range ? std::get_if<std::string>(&*range) : nullptr;
  const bool custom = !range_name || *range_name == core::kLayer3DExportRanges[std::size_t(core::Layer3DExportRange::custom)];
  std::string_view section;
  for (const auto& descriptor : refresh_.properties()) {
    if (!custom && (descriptor.id == core::kLayer3DExportFirstFrame || descriptor.id == core::kLayer3DExportLastFrame))
      continue;
    const auto* definition = core::find_property_definition(descriptor.id);
    if (definition && definition->section != section) {
      section = definition->section;
      auto* title = new AttributeGroupTitle(text(section), body_);
      title->setObjectName(QStringLiteral("layer_3d_export.section.") + text(section));
      form_->addRow(title);
    }
    rows_.add_row(*form_, descriptor);
  }
}

void Layer3DExportControls::update_status() {
  seen_generation_ = Layer3DExportJobs::instance().generation();
  const auto layer = layer_3d_export_target(editor_);
  const auto status = layer ? Layer3DExportJobs::instance().status(*layer) : Layer3DExportStatus{};
  const bool available = layer_3d_export_available();
  export_->setEnabled(available && layer && !status.running);
  cancel_->setVisible(status.running);
  if (status.running) poll_.start();
  else poll_.stop();
  QString message;
  if (!available) message = QStringLiteral("Alembic export is not available in this build.");
  else if (status.running)
    message = QStringLiteral("Exporting frame %1 of %2…").arg(status.done).arg(status.total);
  else if (status.succeeded) {
    message = QStringLiteral("Exported %1").arg(status.path);
    for (const auto& warning : status.warnings) message += QStringLiteral("\n• ") + warning;
  } else if (!status.message.isEmpty())
    message = status.message;
  status_->setText(message);
  status_->setVisible(!message.isEmpty());
}
}  // namespace vecto::ui::windows
