#include "tracking_analysis_section.hpp"
#include "attribute_tooltips.hpp"
#include "collapsible_attribute_section.hpp"
#include "lens_calibration_dialog.hpp"
#include "lens_presets.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/lens_calibrator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QMimeData>
#include <QtCore/QPointer>
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSignalBlocker>
#include <QtGui/QContextMenuEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
// The lens fields: (object name, label, minimum, maximum, decimals, step).
struct LensField final { const char* name; const char* label; double minimum, maximum; int decimals; double step; };
constexpr std::array<LensField, 8> kLensFields{{
    {"tracking.lens.focal", "Focal Length", core::kTrackingLensFocalMin, core::kTrackingLensFocalMax, 1, 1},
    {"tracking.lens.center-x", "Center X", -100000, 100000, 2, 1},
    {"tracking.lens.center-y", "Center Y", -100000, 100000, 2, 1},
    {"tracking.lens.k1", "K1", -core::kLensRadialLimit, core::kLensRadialLimit, 4, .001},
    {"tracking.lens.k2", "K2", -core::kLensRadialLimit, core::kLensRadialLimit, 4, .001},
    {"tracking.lens.k3", "K3", -core::kLensRadialLimit, core::kLensRadialLimit, 4, .001},
    {"tracking.lens.p1", "P1", -core::kLensTangentialLimit, core::kLensTangentialLimit, 5, .0001},
    {"tracking.lens.p2", "P2", -core::kLensTangentialLimit, core::kLensTangentialLimit, 5, .0001}}};
double lens_value(const core::TrackingLens& lens, std::size_t i) {
  switch (i) {
    case 0: return lens.focal;
    case 1: return lens.center.x;
    case 2: return lens.center.y;
    case 3: return lens.k1;
    case 4: return lens.k2;
    case 5: return lens.k3;
    case 6: return lens.p1;
    default: return lens.p2;
  }
}
void set_lens_value(core::TrackingLens& lens, std::size_t i, double value) {
  switch (i) {
    case 0: lens.focal = value; break;
    case 1: lens.center.x = value; break;
    case 2: lens.center.y = value; break;
    case 3: lens.k1 = value; break;
    case 4: lens.k2 = value; break;
    case 5: lens.k3 = value; break;
    case 6: lens.p1 = value; break;
    default: lens.p2 = value; break;
  }
}
} // namespace
TrackingAnalysisSection::TrackingAnalysisSection(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, [this](QString message) { if (failed_) failed_(std::move(message)); },
          [this](const core::ActionResult& result) {
            if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
            refresh(tracker_); if (changed_) changed_();
          }) {
  setObjectName(QStringLiteral("tracking.analysis"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  // Analysis Masks.
  const auto masks = add_attribute_group(layout, QStringLiteral("Analysis Masks"), this);
  masks.section->setObjectName(QStringLiteral("tracking.masks"));
  masks_ = masks.section;
  add_ = new QToolButton(this); add_->setObjectName(QStringLiteral("tracking.masks.add"));
  set_icon_button(add_, u"plus", attribute_tooltip(add_->objectName()), {16, 16});
  add_->setAccessibleName(QStringLiteral("Add Analysis Mask")); add_->setFixedSize(22, 22);
  masks.section->setHeaderWidget(add_);
  connect(add_, &QToolButton::clicked, this, [this] { report(editor_.tracking.add_masks(tracker_, {})); });
  empty_ = new QLabel(QStringLiteral("No analysis masks — add one, or drop shapes here"), this);
  empty_->setObjectName(QStringLiteral("tracking.masks.empty")); empty_->setWordWrap(true);
  empty_->setEnabled(false);
  masks.column->addWidget(empty_);
  rows_layout_ = new QVBoxLayout; rows_layout_->setContentsMargins(0, 0, 0, 0); rows_layout_->setSpacing(3);
  masks.column->addLayout(rows_layout_);
  // Lens.
  const auto lens = add_attribute_group(layout, QStringLiteral("Lens"), this);
  lens.section->setObjectName(QStringLiteral("tracking.lens"));
  lens.section->setDefaultExpanded(false);
  // Header: Lens Calibration (a target clip, TRACK-004 T4b) and the lens presets.
  auto* lens_actions = new QWidget(this);
  auto* lens_row = new QHBoxLayout(lens_actions); lens_row->setContentsMargins(0, 0, 0, 0); lens_row->setSpacing(2);
  calibrate_ = new QToolButton(lens_actions); calibrate_->setObjectName(QStringLiteral("tracking.lens.calibrate"));
  set_icon_button(calibrate_, u"scan", attribute_tooltip(calibrate_->objectName()), {16, 16});
  calibrate_->setAccessibleName(QStringLiteral("Lens Calibration")); calibrate_->setFixedSize(22, 22);
  connect(calibrate_, &QToolButton::clicked, this, [this] {
    open_lens_calibration(window(), editor_, tracker_, [guard = QPointer<TrackingAnalysisSection>(this)] {
      if (!guard) return;
      guard->refresh(guard->tracker_);
      if (guard->changed_) guard->changed_();
    });
  });
  presets_ = new QToolButton(lens_actions); presets_->setObjectName(QStringLiteral("tracking.lens.presets"));
  set_icon_button(presets_, u"library", attribute_tooltip(presets_->objectName()), {16, 16});
  presets_->setAccessibleName(QStringLiteral("Lens presets")); presets_->setFixedSize(22, 22);
  presets_->setPopupMode(QToolButton::InstantPopup);
  auto* preset_menu = new QMenu(presets_);
  preset_menu->setObjectName(QStringLiteral("tracking.lens.presets.menu"));
  presets_->setMenu(preset_menu);
  connect(preset_menu, &QMenu::aboutToShow, this, [this, preset_menu] {
    populate_lens_preset_menu(*preset_menu, window(), editor_, tracker_, [this](QString message) { if (failed_) failed_(std::move(message)); });
  });
  connect(preset_menu, &QMenu::triggered, this, [this] { refresh(tracker_); if (changed_) changed_(); });
  lens_row->addWidget(calibrate_); lens_row->addWidget(presets_);
  lens.section->setHeaderWidget(lens_actions);
  lens_mode_ = new QComboBox(this); lens_mode_->setObjectName(QStringLiteral("tracking.lens.mode"));
  lens_mode_->addItems({QStringLiteral("No Calibration"), QStringLiteral("Known Calibration")});
  lens_mode_->setToolTip(attribute_tooltip(lens_mode_->objectName())); lens_mode_->setAccessibleName(QStringLiteral("Lens calibration"));
  lens.column->addWidget(lens_mode_);
  connect(lens_mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->lens;
    // A new calibration starts centred with a focal length of the long side (no distortion yet);
    // one set before keeps its values.
    if (index == 1 && tracker->lens == core::TrackingLens{})
      next = core::default_tracking_lens(double(tracker->source.width), double(tracker->source.height));
    else next.known = index == 1;
    report(editor_.tracking.set_lens(tracker_, next, index == 1 ? "Known Lens Calibration" : "No Lens Calibration"));
  });
  lens_model_ = new QComboBox(this); lens_model_->setObjectName(QStringLiteral("tracking.lens.model"));
  for (const auto label : core::kLensModelLabels) lens_model_->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  lens_model_->setToolTip(attribute_tooltip(lens_model_->objectName())); lens_model_->setAccessibleName(QStringLiteral("Lens model"));
  lens.column->addWidget(lens_model_);
  connect(lens_model_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    if (!tracker) return;
    auto next = tracker->lens;
    next.model = static_cast<core::LensModelKind>(index);
    report(editor_.tracking.set_lens(tracker_, next, "Lens Model"));
  });
  auto* row = new QHBoxLayout; row->setContentsMargins(0, 0, 0, 0); row->setSpacing(6);
  for (std::size_t i = 0; i < kLensFields.size(); ++i) {
    const auto& spec = kLensFields[i];
    auto* field = ui::make_numeric_field(QString::fromLatin1(spec.label), i == 0 ? 1000 : 0,
        {.object_name = QString::fromLatin1(spec.name), .accessible_name = QStringLiteral("Lens ") + QString::fromLatin1(spec.label),
         .minimum = spec.minimum, .maximum = spec.maximum, .decimals = spec.decimals, .step = spec.step, .keyboard_tracking = false,
         .suffix = i < 3 ? QStringLiteral(" px") : QString{}}, this);
    field->setToolTip(attribute_tooltip(QString::fromLatin1(spec.name)));
    lens_fields_[i] = field;
    auto* editor_field = field->editor();
    connect(editor_field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, i](double value) {
      edit_lens([i, value](core::TrackingLens& lens) { set_lens_value(lens, i, value); });
    });
    connect(editor_field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    editor_field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    // Reset: the new-calibration default (focal = long side, centre of the frame, no distortion).
    editor_field->setResetCallback([this, i] {
      const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
      if (!tracker) return;
      const auto rest = core::default_tracking_lens(double(tracker->source.width), double(tracker->source.height));
      auto next = tracker->lens; set_lens_value(next, i, lens_value(rest, i));
      report(editor_.tracking.set_lens(tracker_, next, "Reset Lens Value"));
    });
    // Rows: Focal Length | Center X, Y | K1, K2 | K3 | P1, P2.
    if (i == 0 || i == 1 || i == 3 || i == 5 || i == 6) {
      row = new QHBoxLayout; row->setContentsMargins(0, 0, 0, 0); row->setSpacing(6); lens.column->addLayout(row);
    }
    row->addWidget(field, 1);
  }
  setAcceptDrops(true);
}
void TrackingAnalysisSection::edit_lens(const std::function<void(core::TrackingLens&)>& change) {
  if (refreshing_) return;
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  if (!tracker || !gesture_.begin("Edit Lens Calibration")) return;
  auto next = tracker->lens;
  change(next);
  gesture_.check(editor_.tracking.set_lens(tracker_, next));
}
void TrackingAnalysisSection::report(const core::ActionResult& result) {
  if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
  refresh(tracker_);
  if (changed_) changed_();
}
void TrackingAnalysisSection::rebuild_rows(std::size_t count) {
  // Structural: rows exist per entry (a refresh never rebuilds rows of an unchanged count).
  while (rows_.size() > count) { rows_.back().widget->deleteLater(); rows_.pop_back(); }
  while (rows_.size() < count) {
    const std::size_t index = rows_.size();
    Row row;
    row.widget = new QWidget(this);
    row.widget->setObjectName(QStringLiteral("tracking.mask.row"));
    auto* layout = new QHBoxLayout(row.widget); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
    row.mode = new QComboBox(row.widget); row.mode->setObjectName(QStringLiteral("tracking.mask.mode"));
    row.mode->addItems({QStringLiteral("Exclude"), QStringLiteral("Include")});
    row.mode->setToolTip(attribute_tooltip(row.mode->objectName())); row.mode->setAccessibleName(QStringLiteral("Analysis mask mode"));
    layout->addWidget(row.mode);
    row.shape = new ObjectReferencePicker({[this, index](std::optional<core::Uuid> shape) {
          if (refreshing_) return;
          // Clearing an entry that has no shape yet removes it (a dismissed draft).
          const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
          if (!shape && tracker && index < tracker->masks.size() && tracker->masks[index].shape.empty()) {
            report(editor_.tracking.remove_masks(tracker_, {index})); return;
          }
          report(editor_.tracking.set_mask_shape(tracker_, index, shape.value_or(core::Uuid{})));
        },
        [this](const core::Uuid& id) {
          const auto& document = editor_.session.displayed_document();
          return document.contains_node(id) ? QString::fromStdString(std::string(document.name_of(id))) : QStringLiteral("Missing shape");
        }, {}, {}, {}}, row.widget);
    row.shape->setObjectName(QStringLiteral("tracking.mask.shape"));
    row.shape->setToolTip(attribute_tooltip(row.shape->objectName()));
    row.shape->setLabels(QStringLiteral("Analysis mask shape"), QStringLiteral("Pick a shape"), QStringLiteral("Pick the mask's shape on the canvas or the Object Manager"),
        QStringLiteral("Clear the mask's shape"));
    row.shape->setClearWhenEmpty(true);
    layout->addWidget(row.shape, 1);
    // The entry's actions (Move Up/Down, Holdout from Mask, Remove): the picker keeps its own menu.
    row.remove = new QToolButton(row.widget); row.remove->setObjectName(QStringLiteral("tracking.mask.actions"));
    set_icon_button(row.remove, u"ellipsis", attribute_tooltip(row.remove->objectName()), {16, 16});
    row.remove->setAccessibleName(QStringLiteral("Analysis mask actions")); row.remove->setFixedSize(22, 22);
    layout->addWidget(row.remove);
    connect(row.mode, &QComboBox::currentIndexChanged, this, [this, index](int mode) {
      if (refreshing_ || mode < 0) return;
      report(editor_.tracking.set_mask_mode(tracker_, {index}, mode == 1 ? core::TrackingMaskMode::include : core::TrackingMaskMode::exclude));
    });
    connect(row.remove, &QToolButton::clicked, this, [this, index, button = row.remove] {
      row_menu(index, button->mapToGlobal(QPoint(0, button->height())));
    });
    row.widget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(row.widget, &QWidget::customContextMenuRequested, this, [this, index, widget = row.widget](QPoint at) {
      row_menu(index, widget->mapToGlobal(at));
    });
    rows_layout_->addWidget(row.widget);
    rows_.push_back(row);
  }
}
void TrackingAnalysisSection::row_menu(std::size_t index, QPoint global) {
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  if (!tracker || index >= tracker->masks.size()) return;
  QMenu menu(this);
  auto* up = menu.addAction(QStringLiteral("Move Up")); up->setEnabled(index > 0);
  auto* down = menu.addAction(QStringLiteral("Move Down")); down->setEnabled(index + 1 < tracker->masks.size());
  menu.addSeparator();
  // Occlusion matte (spec 9): the existing Mask object path, no second mask system.
  const auto inserts = editor_.tracking.pinned_inserts(tracker_);
  auto* holdout = menu.addAction(QStringLiteral("Holdout from Mask"));
  holdout->setObjectName(QStringLiteral("tracking.mask.holdout"));
  holdout->setToolTip(attribute_tooltip(holdout->objectName()));
  holdout->setEnabled(!tracker->masks[index].shape.empty() && !inserts.empty());
  menu.addSeparator();
  auto* remove = menu.addAction(QStringLiteral("Remove"));
  const auto* chosen = menu.exec(global);
  if (chosen == up) report(editor_.tracking.move_mask(tracker_, index, -1));
  else if (chosen == down) report(editor_.tracking.move_mask(tracker_, index, 1));
  else if (chosen == holdout) report(editor_.tracking.holdout_from_mask(tracker_, index));
  else if (chosen == remove) report(editor_.tracking.remove_masks(tracker_, {index}));
}
void TrackingAnalysisSection::refresh(core::Uuid tracker_id) {
  const QScopedValueRollback guard(refreshing_, true);
  if (!gesture_) tracker_ = tracker_id;
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  const std::size_t count = tracker ? tracker->masks.size() : 0;
  rebuild_rows(count);
  empty_->setVisible(count == 0);
  const bool editable = tracker != nullptr;
  add_->setEnabled(editable && count < core::kTrackingMaskLimit);
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto& mask = tracker->masks[i];
    const QSignalBlocker blocker(rows_[i].mode);
    rows_[i].mode->setCurrentIndex(mask.mode == core::TrackingMaskMode::include ? 1 : 0);
    rows_[i].shape->setReference(mask.shape.empty() ? std::nullopt : std::optional{mask.shape});
  }
  const auto lens = tracker ? tracker->lens : core::TrackingLens{};
  {
    const QSignalBlocker blocker(lens_mode_);
    lens_mode_->setCurrentIndex(lens.known ? 1 : 0);
    lens_mode_->setEnabled(editable && tracker->source.width > 0);
  }
  {
    const QSignalBlocker blocker(lens_model_);
    lens_model_->setCurrentIndex(int(lens.model));
    lens_model_->setEnabled(editable && lens.known);
  }
  calibrate_->setEnabled(editable && core::lens_calibrator_available());
  presets_->setEnabled(editable);
  if (!gesture_)
    for (std::size_t i = 0; i < lens_fields_.size(); ++i) {
      auto* field = lens_fields_[i]->editor();
      const QSignalBlocker blocker(field);
      set_numeric_mixed(*field, false, lens_value(lens, i));
      lens_fields_[i]->setEnabled(editable && lens.known);
    }
}
void TrackingAnalysisSection::dragEnterEvent(QDragEnterEvent* event) {
  if (object_reference_from_mime(event->mimeData())) { event->setDropAction(Qt::CopyAction); event->accept(); return; }
  event->ignore();
}
void TrackingAnalysisSection::dragMoveEvent(QDragMoveEvent* event) {
  if (object_reference_from_mime(event->mimeData())) { event->setDropAction(Qt::CopyAction); event->accept(); return; }
  event->ignore();
}
void TrackingAnalysisSection::dropEvent(QDropEvent* event) {
  const auto shape = object_reference_from_mime(event->mimeData());
  if (!shape) { event->ignore(); return; }
  event->setDropAction(Qt::CopyAction); event->accept();
  report(editor_.tracking.add_masks(tracker_, {*shape}));
}
} // namespace vecto::ui::windows
