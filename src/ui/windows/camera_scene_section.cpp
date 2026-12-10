#include "camera_scene_section.hpp"
#include "attribute_tooltips.hpp"
#include "collapsible_attribute_section.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <QtCore/QEvent>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
using Kind = core::TrackingCommands::ScenePickKind;
QToolButton* text_button(QWidget* parent, QHBoxLayout* row, QStringView icon, const QString& name, const QString& text) {
  auto* button = new QToolButton(parent);
  button->setObjectName(name);
  set_icon_button(button, icon, attribute_tooltip(name), {16, 16});
  button->setText(text);
  button->setAccessibleName(text);
  button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  button->setCheckable(true);
  row->addWidget(button);
  return button;
}
} // namespace

CameraSceneSection::CameraSceneSection(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                                       QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, [this](QString message) { if (failed_) failed_(std::move(message)); },
          [this](const core::ActionResult& result) {
            if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
            refresh(tracker_); if (changed_) changed_();
          }) {
  setObjectName(QStringLiteral("tracking.scene"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  const auto group = add_attribute_group(layout, QStringLiteral("Scene"), this);
  group.section->setObjectName(QStringLiteral("tracking.scene.section"));
  // Align: the scene's ground, origin and scale from landmark picks on the canvas.
  auto* align = new QHBoxLayout; align->setContentsMargins(0, 0, 0, 0); align->setSpacing(2);
  ground_ = text_button(this, align, u"layers", QStringLiteral("tracking.scene.ground"), QStringLiteral("Set Ground"));
  origin_ = text_button(this, align, u"crosshair", QStringLiteral("tracking.scene.origin"), QStringLiteral("Set Origin"));
  distance_button_ = text_button(this, align, u"move-horizontal", QStringLiteral("tracking.scene.known-distance"), QStringLiteral("Known Distance"));
  reset_ = new QToolButton(this); reset_->setObjectName(QStringLiteral("tracking.scene.reset"));
  set_icon_button(reset_, u"undo-2", attribute_tooltip(reset_->objectName()), {16, 16});
  reset_->setAccessibleName(QStringLiteral("Reset Scene Alignment")); reset_->setFixedSize(22, 22);
  align->addWidget(reset_);
  align->addStretch(1);
  group.column->addLayout(align);
  connect(ground_, &QToolButton::clicked, this, [this] {
    const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
    const bool rotation = tracker && tracker->solve && tracker->solve->outcome == core::CameraSolveOutcome::rotation_only;
    pick(int(rotation ? Kind::directions : Kind::ground));
  });
  connect(origin_, &QToolButton::clicked, this, [this] { pick(int(Kind::origin)); });
  connect(distance_button_, &QToolButton::clicked, this, [this] { pick(int(Kind::distance)); });
  connect(reset_, &QToolButton::clicked, this, [this] { editor_.tracking.cancel_scene_pick(); report(editor_.tracking.reset_scene_alignment(tracker_)); });
  // Distance: the known distance between the two picked landmarks (the artboard's length units).
  distance_ = ui::make_numeric_field(QStringLiteral("Distance"), 0,
      {.object_name = QStringLiteral("tracking.scene.distance"), .accessible_name = QStringLiteral("Known distance"),
       .minimum = 0, .maximum = 1e9, .decimals = 2, .step = 1, .keyboard_tracking = false, .special_value_text = QStringLiteral("Not set")}, this);
  distance_->setToolTip(attribute_tooltip(QStringLiteral("tracking.scene.distance")));
  group.column->addWidget(distance_);
  auto* field = distance_->editor();
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    // The value after a pair's picks confirms it (one step); later edits rescale (one step per gesture).
    const auto& pending = editor_.tracking.scene_pick();
    if (pending.kind == Kind::distance) return;  // confirmed by Enter (editingFinished)
    if (!gesture_.begin("Set Known Distance")) return;
    gesture_.check(editor_.tracking.set_scene_distance(tracker_, value));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
    if (editor_.tracking.scene_pick().kind == Kind::distance && editor_.tracking.scene_pick().picks.size() == 2) {
      report(editor_.tracking.confirm_known_distance(distance_->editor()->value()));
      return;
    }
    gesture_.commit();
  });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  // Add Card: a new Card (a Rectangle) placed in the scene, drawn through the Solved Camera.
  auto* cards = new QHBoxLayout; cards->setContentsMargins(0, 0, 0, 0); cards->setSpacing(2);
  auto* label = new QLabel(QStringLiteral("Add Card"), this);
  label->setObjectName(QStringLiteral("tracking.scene.cards-label"));
  cards->addWidget(label);
  on_landmark_ = text_button(this, cards, u"pin", QStringLiteral("tracking.scene.card-landmark"), QStringLiteral("On Landmark"));
  on_ground_ = text_button(this, cards, u"rectangle-horizontal", QStringLiteral("tracking.scene.card-ground"), QStringLiteral("On Ground"));
  cards->addStretch(1);
  group.column->addLayout(cards);
  connect(on_landmark_, &QToolButton::clicked, this, [this] { pick(int(Kind::place_landmark)); });
  connect(on_ground_, &QToolButton::clicked, this, [this] { pick(int(Kind::place_ground)); });
  // 3D Layer: where the tracker's new 3-D content goes (the Solved Camera, Dense Point Clouds, new Cards).
  auto* layer_row = new QHBoxLayout;
  layer_row->setContentsMargins(0, 0, 0, 0);
  layer_row->setSpacing(6);
  auto* layer_label = new QLabel(QStringLiteral("3D Layer"), this);
  layer_label->setObjectName(QStringLiteral("tracking.scene.layer-label"));
  layer_label->setToolTip(attribute_tooltip(QStringLiteral("tracking.scene.layer")));
  layer_row->addWidget(layer_label);
  layer_ = new ObjectReferencePicker({[this](std::optional<core::Uuid> layer) {
        if (refreshing_) return;
        report(editor_.tracking.set_layer_3d(tracker_, layer.value_or(core::Uuid{})));
      },
      [this](const core::Uuid& id) {
        const auto& document = editor_.session.displayed_document();
        return document.contains_node(id) ? QString::fromStdString(std::string(document.name_of(id))) : QStringLiteral("Missing 3D Layer");
      }, {}, {}, {}}, this);
  layer_->setObjectName(QStringLiteral("tracking.scene.layer"));
  layer_->setToolTip(attribute_tooltip(layer_->objectName()));
  layer_->setLabels(QStringLiteral("Tracker 3D Layer"), QStringLiteral("Artboard's 3D Layer"),
      QStringLiteral("Pick the 3D Layer on the canvas or the Object Manager"), QStringLiteral("Use the artboard's 3D Layer"));
  layer_label->setBuddy(layer_);
  layer_row->addWidget(layer_, 1);
  group.column->addLayout(layer_row);
  state_ = new QLabel(this); state_->setObjectName(QStringLiteral("tracking.scene.state"));
  state_->setWordWrap(true); state_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  state_->setToolTip(attribute_tooltip(state_->objectName()));
  state_->installEventFilter(this);
  group.column->addWidget(state_);
}

bool CameraSceneSection::eventFilter(QObject* watched, QEvent* event) {
  if (watched == state_ && event->type() == QEvent::Resize) fit_state();
  return QWidget::eventFilter(watched, event);
}

void CameraSceneSection::fit_state() {
  // The inspector's groups keep their size hint: a wrapped line asks for its height at its width.
  const int height = state_->heightForWidth(state_->width() > 0 ? state_->width() : state_->sizeHint().width());
  if (height > 0 && height != state_->minimumHeight()) state_->setMinimumHeight(height);
}

void CameraSceneSection::pick(int kind) {
  const auto value = Kind(kind);
  // A second click on the running mode's button cancels it.
  if (editor_.tracking.scene_pick().kind == value) {
    editor_.tracking.cancel_scene_pick();
    editor_.tracking.status("Scene pick cancelled");
    refresh(tracker_); if (changed_) changed_();
    return;
  }
  report(editor_.tracking.begin_scene_pick(tracker_, value));
}

void CameraSceneSection::report(const core::ActionResult& result) {
  if (!result.ok && failed_ && !result.message.empty()) failed_(QString::fromStdString(result.message));
  else if (result.ok && !result.message.empty()) editor_.tracking.status(result.message);
  refresh(tracker_);
  if (changed_) changed_();
}

void CameraSceneSection::refresh(core::Uuid tracker_id) {
  tracker_ = tracker_id;
  const auto& document = editor_.session.document();
  const auto* tracker = document.motion_tracking.find(tracker_);
  const auto* solve = tracker ? tracker->solve.get() : nullptr;
  const bool idle = !editor_.tracking.progress().running && tracker && !document.effective_lock(tracker_, core::LockScope::full_branch);
  const auto depth_reason = core::scene_unusable_reason(solve, true), any_reason = core::scene_unusable_reason(solve, false);
  const bool rotation = solve && solve->outcome == core::CameraSolveOutcome::rotation_only;
  const auto& pick = editor_.tracking.scene_pick();
  const bool picking = pick.kind != Kind::none && pick.tracker == tracker_;
  const auto enable = [&](QToolButton* button, bool on, const std::string& reason, Kind kind) {
    const QSignalBlocker block(button);
    button->setEnabled(idle && on);
    button->setChecked(picking && pick.kind == kind);
    button->setToolTip(on || reason.empty() ? attribute_tooltip(button->objectName()) : QString::fromStdString(reason));
  };
  ground_->setText(rotation ? QStringLiteral("Set Up / Forward") : QStringLiteral("Set Ground"));
  enable(ground_, any_reason.empty(), any_reason, rotation ? Kind::directions : Kind::ground);
  enable(origin_, depth_reason.empty(), depth_reason, Kind::origin);
  enable(distance_button_, depth_reason.empty(), depth_reason, Kind::distance);
  const bool ground = solve && any_reason.empty() &&
      core::scene_ground_height(core::camera_scene_frame(*solve, tracker->scene)).has_value();
  enable(on_landmark_, any_reason.empty(), any_reason, Kind::place_landmark);
  enable(on_ground_, ground, depth_reason.empty() ? std::string("Set Ground first: a card stands on the aligned ground") : depth_reason,
         Kind::place_ground);
  reset_->setEnabled(idle && tracker && tracker->scene != core::CameraSceneAlignment{});
  {
    refreshing_ = true;
    layer_->setReference(tracker && !tracker->layer_3d.empty() ? std::optional{tracker->layer_3d} : std::nullopt);
    refreshing_ = false;
  }
  layer_->setEnabled(idle);
  // Distance: the accepted known distance, or the picked pair's current distance to confirm.
  const auto* board = tracker ? document.owning_artboard(tracker_) : nullptr;
  if (board) distance_->editor()->setLengthUnit(board->settings.unit);
  const bool awaiting = picking && pick.kind == Kind::distance && pick.picks.size() == 2;
  const auto measured = tracker ? editor_.tracking.scene_pair_distance(tracker_) : std::nullopt;
  {
    const QSignalBlocker block(distance_->editor());
    refreshing_ = true;
    // Only typing or a scrub keeps its own value: a focused field still shows an Undo (review m5).
    if (!distance_->editor()->typingActive() && !gesture_) {
      if (awaiting && measured) distance_->editor()->setValue(*measured);
      else distance_->editor()->setValue(tracker ? tracker->scene.distance : 0);  // 0: "Not set"
    }
    refreshing_ = false;
  }
  distance_->setEnabled(idle && (awaiting || (tracker && tracker->scene.distance > 0)));
  if (awaiting && !distance_->editor()->hasFocus()) { distance_->editor()->setFocus(); distance_->editor()->selectAll(); }
  QString text;
  if (picking) text = QString::fromStdString(editor_.tracking.scene_pick_prompt());
  else if (!any_reason.empty()) text = QString::fromStdString(any_reason);
  else text = QString::fromStdString(editor_.tracking.scene_status(tracker_));
  state_->setText(text);
  fit_state();
  // A pick that just started (from any entry point) brings the Scene rows into view.
  const int shown = picking ? int(pick.kind) : 0;
  if (shown && shown != shown_pick_) {
    // The rows, then the whole state line; once more after the inspector's relayout has grown its
    // scroll range for a longer state line.
    const auto reveal = [this] {
      for (auto* above = parentWidget(); above; above = above->parentWidget())
        if (auto* area = qobject_cast<QScrollArea*>(above)) {
          area->ensureWidgetVisible(this, 0, 8);
          area->ensureWidgetVisible(state_, 0, 8);
          break;
        }
    };
    QTimer::singleShot(0, this, reveal);
    QTimer::singleShot(120, this, reveal);
  }
  shown_pick_ = shown;
}
} // namespace vecto::ui::windows
