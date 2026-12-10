#include "splat_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include "vecto/core/surface_reconstruction.hpp"

#include <QtCore/QLocale>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}

}  // namespace

SplatControls::SplatControls(core::EditorServices& editor, std::function<void()> changed,
                             std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      changed_(std::move(changed)),
      preview_(std::move(preview)),
      failed_(std::move(failed)),
      edit_(editor_, [this](QString message) { failed_(std::move(message)); },
            [this](const core::ActionResult& result) {
              if (!result.ok) failed_(text(result.message));
              QTimer::singleShot(0, this, [this] { changed_(); });
            }),
      rows_(editor_, refresh_, edit_,
            {.number_row = "SplatField_", .number_field = "Splat_", .check = "Splat_", .choice = "Splat_",
             .label = {}, .stream = "Edit Gaussian Splat", .color = "Edit Gaussian Splat",
             .edit = "Edit Gaussian Splat", .reset = "Reset Gaussian Splat Attribute"},
            [this](std::string_view id) { return default_value(id); }, [this] { changed_(); },
            [this] { preview_(); }, [this](QString message) { failed_(std::move(message)); }) {
  setObjectName("SplatControls");
  form_ = new QFormLayout(this);
  form_->setContentsMargins(0, 0, 0, 0);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
}

std::optional<core::PropertyValue> SplatControls::default_value(std::string_view id) const {
  core::GaussianSplatIntent defaults;
  // The crop box resets to the capture's robust bounds, as Place sets it (3.2).
  const auto& document = editor_.session.document();
  for (const auto& owner : editor_.session.inspected_selection().ordered) {
    if (const auto* image = document.raster.find_image(owner); image && image->splat) {
      for (std::size_t axis = 0; axis < 3; ++axis) {
        defaults.crop_center[axis] = 0.5 * (image->splat->robust_minimum[axis] + image->splat->robust_maximum[axis]);
        defaults.crop_size[axis] = image->splat->robust_maximum[axis] - image->splat->robust_minimum[axis];
      }
      break;
    }
  }
  for (const auto& spec : core::splat_number_specs()) {
    if (spec.id == id) return spec.read(defaults);
  }
  for (const auto& spec : core::splat_bool_specs()) {
    if (spec.id == id) return spec.read(defaults);
  }
  for (const auto& spec : core::splat_choice_specs()) {
    if (spec.id == id) return std::string(spec.choices[static_cast<std::size_t>(spec.read(defaults))]);
  }
  return std::nullopt;
}

void SplatControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  edit_.release();
  static constexpr std::array<std::string_view, 1> prefixes{"splat."};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  setVisible(!descriptors.empty());
  if (refresh_.update(editor_, std::move(descriptors), {"splat"}, true)) {
    InspectorRefresh::refresh_animation(this);
    update_shadow_rows();
    update_points_row();
    return;
  }
  shadow_rows_ = {};
  while (form_->count()) {
    auto* item = form_->takeAt(0);
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  std::string_view section;
  const auto& properties = refresh_.properties();
  for (std::size_t index = 0; index < properties.size(); ++index) {
    const auto& descriptor = properties[index];
    const auto* definition = core::find_property_definition(descriptor.id);
    if (!definition) continue;
    if (definition->section != section) {
      section = definition->section;
      form_->addRow(new AttributeGroupTitle(text(section), this));
    }
    // Crop Center and Crop Size: one labelled row of X, Y and Z scrub fields.
    const std::string_view stem = std::string_view(descriptor.id).substr(0, descriptor.id.size() - 1);
    if (descriptor.id.ends_with(".x") && index + 2 < properties.size() &&
        properties[index + 1].id == std::string(stem) + "y" && properties[index + 2].id == std::string(stem) + "z") {
      auto* container = new QWidget(this);
      auto* row = new QHBoxLayout(container);
      row->setContentsMargins(0, 0, 0, 0);
      row->setSpacing(4);
      static constexpr std::array<const char*, 3> axes{"X", "Y", "Z"};
      for (unsigned axis = 0; axis < 3; ++axis) {
        row->addWidget(rows_.number(properties[index + axis], container, axes[axis]));
      }
      QString caption = text(descriptor.label);
      caption.chop(2);  // "Crop Center X" -> "Crop Center"
      form_->addRow(rows_.label(caption, container, descriptor), container);
      index += 2;
      continue;
    }
    if (descriptor.id == "splat.cast_shadows" || descriptor.id == "splat.receive_shadows") {
      shadow_rows_[descriptor.id == "splat.cast_shadows" ? 0 : 1] = rows_.add_boolean(*form_, descriptor);
      continue;
    }
    rows_.add_row(*form_, descriptor);
  }
  if (!properties.empty()) add_points_row();
  update_shadow_rows();
  update_points_row();
}

void SplatControls::add_points_row() {
  form_->addRow(new AttributeGroupTitle(QStringLiteral("Points"), this));
  auto* container = new QWidget(this);
  auto* row = new QHBoxLayout(container);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);
  mesh_ = new QPushButton(QStringLiteral("Mesh"), container);
  mesh_->setObjectName(QStringLiteral("splat.points.mesh"));
  mesh_->setAccessibleName(QStringLiteral("Mesh points"));
  row->addWidget(mesh_);
  points_status_ = new QLabel(container);
  points_status_->setObjectName(QStringLiteral("splat.points.status"));
  points_status_->setWordWrap(true);
  row->addWidget(points_status_, 1);
  form_->addRow(container);

  connect(mesh_, &QPushButton::clicked, this, [this] {
    auto& points = editor_.splat_points;
    if (points.meshing()) {
      points.stop_mesh();
    } else {
      const auto primary = editor_.session.inspected_selection().primary;
      const auto result = primary ? points.mesh(*primary) : core::ActionResult{false, "Select a Gaussian Splat"};
      if (!result.ok) failed_(text(result.message));
    }
    update_points_row();
  });
}

void SplatControls::update_points_row() {
  if (!mesh_ || !points_status_) return;
  const auto& points = editor_.splat_points;
  const auto& selection = editor_.session.inspected_selection();
  const auto& progress = points.progress();
  const bool available = core::surface_reconstruction_available();
  const bool running = points.meshing();
  mesh_->setText(running ? QStringLiteral("Stop") : QStringLiteral("Mesh"));
  // One object is meshed at a time: the primary Gaussian Splat of the selection.
  mesh_->setEnabled(available && (running || selection.primary.has_value()));
  mesh_->setToolTip(available ? attribute_tooltip(QStringLiteral("splat.points.mesh"))
                              : QStringLiteral("Meshing is unavailable in this build"));

  QString status;
  const bool own_job = selection.primary && progress.owner == *selection.primary;
  if (running || (own_job && !progress.message.empty())) {
    status = text(progress.message);
  }
  if (!running && selection.primary) {
    // What the object's points are doing now comes first: selected, then deleted.
    QStringList counts;
    const auto selected = points.selected(*selection.primary).size();
    if (selected > 0) counts.push_back(QStringLiteral("%1 selected").arg(QLocale().toString(qulonglong(selected))));
    const auto* image = editor_.session.document().raster.find_image(*selection.primary);
    const auto deleted = image && image->splat ? image->splat->deleted.deleted() : 0;
    if (deleted > 0) counts.push_back(QStringLiteral("%1 deleted").arg(QLocale().toString(qulonglong(deleted))));
    if (!status.isEmpty()) counts.push_back(status);
    status = counts.join(QStringLiteral(" · "));
  }
  points_status_->setText(status);
}

void SplatControls::update_shadow_rows() {
  bool lit = true;
  for (const auto& descriptor : refresh_.properties()) {
    if (descriptor.id != "splat.light_response") continue;
    const auto* value = descriptor.common_value ? std::get_if<double>(&*descriptor.common_value) : nullptr;
    lit = descriptor.mixed || !value || *value > 0;
  }
  for (const auto& row : shadow_rows_) {
    if (!row) continue;
    row->setEnabled(lit);
    if (auto* label = form_->labelForField(row)) {
      // The shared theme colours form labels; this property opts the label into its
      // disabled colour, so the whole row dims in every theme.
      if (!label->property("dimsWithRow").toBool()) {
        label->setProperty("dimsWithRow", true);
        label->style()->unpolish(label);
        label->style()->polish(label);
      }
      label->setEnabled(lit);
    }
  }
}

}  // namespace vecto::ui::windows
