#include "rig_binding_bone_controls.hpp"

#include "attribute_group_header.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rig_weight_overlay.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QMimeData>
#include <QtCore/QSignalBlocker>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr int kIndent = 12;  // logical pixels per hierarchy level

QColor bone_color(std::size_t index) {
  const auto argb = core::rig_weight_bone_color(index);
  return QColor::fromRgba(argb);
}
}  // namespace

RigBindingBoneControls::RigBindingBoneControls(core::EditorServices& editor, std::function<void()> changed,
                                               std::function<void()> preview, std::function<void(QString)> failed,
                                               QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("RigBindingBones"));
  setAcceptDrops(true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  auto* title = new AttributeGroupTitle(QStringLiteral("Bones"), this);
  title->setToolTip(QStringLiteral(
      "The Bones this binding follows, in their hierarchy, each in the color it shows on the canvas while the "
      "binding is selected. Drag Bones here from the Object Manager (a Bone brings every Bone below it), or select "
      "Bones, Ctrl-click the binding last and choose Add Selected Bones."));
  layout->addWidget(title);
  rows_layout_ = new QVBoxLayout;
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(2);
  layout->addLayout(rows_layout_);
  empty_ = new QLabel(QStringLiteral("Drag Bones here from the Object Manager"), this);
  empty_->setAlignment(Qt::AlignCenter);
  empty_->setMinimumHeight(36);
  empty_->setEnabled(false);
  layout->addWidget(empty_);
  auto* buttons = new QHBoxLayout;
  buttons->setContentsMargins(0, 0, 0, 0);
  add_ = new QPushButton(QStringLiteral("Add Selected Bones"), this);
  add_->setObjectName(QStringLiteral("RigBindingAddSelectedBones"));
  add_->setToolTip(QStringLiteral(
      "Add the selected Bones to the binding (select the Bones, then Ctrl-click the binding last); the binding is "
      "captured again"));
  rebind_ = new QPushButton(QStringLiteral("Rebind"), this);
  rebind_->setObjectName(QStringLiteral("RigBindingRebind"));
  rebind_->setToolTip(QStringLiteral(
      "Capture the binding again at the current pose: the current pose becomes the bind pose and a Mesh binding "
      "meshes the artwork as it is now. Painted weights are kept."));
  buttons->addWidget(add_);
  buttons->addWidget(rebind_);
  layout->addLayout(buttons);
  connect(add_, &QPushButton::clicked, this, [this] {
    std::vector<core::Uuid> bones;
    for (const auto& id : editor_.session.selection().ordered)
      if (core::bone_of(editor_.session.document(), id)) bones.push_back(id);
    if (bones.empty()) {
      failed_(QStringLiteral("Select Bones, then Ctrl-click the binding last, or drag Bones here from the Object Manager"));
      return;
    }
    add(bones);
  });
  connect(rebind_, &QPushButton::clicked, this, [this] { report(editor_.drawing_layers.rebind_rig()); });
  hide();
}

std::optional<core::Uuid> RigBindingBoneControls::binding() const {
  const auto& document = editor_.session.document();
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* bend = document.find_bend(id); bend && bend->kind == core::DeformerKind::rig_binding) return id;
  return std::nullopt;
}

std::vector<std::pair<core::Uuid, int>> RigBindingBoneControls::ordered_bones() const {
  std::vector<std::pair<core::Uuid, int>> result;
  const auto& document = editor_.session.document();
  const auto* bend = shown_binding_ ? document.find_bend(*shown_binding_) : nullptr;
  if (!bend) return result;
  const auto bound = [&](const core::Uuid& id) {
    return std::ranges::find(bend->rig_binding.route, id, &core::RigBindingBone::bone) != bend->rig_binding.route.end();
  };
  // Depth: bound Bones above it.
  const auto depth = [&](const core::Uuid& id) {
    int levels = 0;
    for (auto node = document.parent_of(id); node; node = document.parent_of(*node)) levels += bound(*node);
    return levels;
  };
  // Hierarchy order: the order the Object Manager shows.
  const auto* board = document.owning_artboard(*shown_binding_);
  if (!board) return result;
  const auto walk = [&](auto&& self, const core::Uuid& id) -> void {
    if (bound(id)) result.emplace_back(id, depth(id));
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& id : board->children) walk(walk, id);
  return result;
}

std::vector<core::Uuid> RigBindingBoneControls::bones_of(const std::vector<core::Uuid>& ids) const {
  std::vector<core::Uuid> bones;
  const auto& document = editor_.session.document();
  const auto collect = [&](auto&& self, const core::Uuid& id) -> void {
    if (core::bone_of(document, id) && std::ranges::find(bones, id) == bones.end()) bones.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children)
        if (document.find_group(child)) self(self, child);
  };
  for (const auto& id : ids)
    if (document.find_group(id)) collect(collect, id);
  return bones;
}

void RigBindingBoneControls::add(const std::vector<core::Uuid>& bones) {
  const auto id = binding();
  const auto* bend = id ? editor_.session.document().find_bend(*id) : nullptr;
  if (!bend) return;
  std::vector<core::Uuid> next;
  for (const auto& entry : bend->rig_binding.route) next.push_back(entry.bone);
  for (const auto& bone : bones)
    if (std::ranges::find(next, bone) == next.end()) next.push_back(bone);
  if (next.size() == bend->rig_binding.route.size()) return;
  report(editor_.drawing_layers.set_rig_binding_bones(*id, std::move(next)));
}

void RigBindingBoneControls::report(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
  changed_();
  refresh();
}

void RigBindingBoneControls::dragEnterEvent(QDragEnterEvent* event) {
  if (!binding() || bones_of(object_references_from_mime(event->mimeData())).empty()) return;
  event->acceptProposedAction();
  dropping_ = true;
  update();
}

void RigBindingBoneControls::dragLeaveEvent(QDragLeaveEvent* event) {
  dropping_ = false;
  update();
  QWidget::dragLeaveEvent(event);
}

void RigBindingBoneControls::dropEvent(QDropEvent* event) {
  dropping_ = false;
  update();
  const auto bones = bones_of(object_references_from_mime(event->mimeData()));
  if (bones.empty()) return;
  event->acceptProposedAction();
  add(bones);
}

void RigBindingBoneControls::paintEvent(QPaintEvent* event) {
  QWidget::paintEvent(event);
  if (!dropping_) return;
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor("#E8A468")), 1.5, Qt::DashLine));
  painter.setBrush(Qt::NoBrush);
  const qreal radius = ui_corner_radius(4, this);
  painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius, radius);
}

void RigBindingBoneControls::rebuild(const std::vector<std::pair<core::Uuid, int>>& bones) {
  for (auto& row : rows_) {
    row.line->hide();
    row.line->deleteLater();
  }
  rows_.clear();
  const auto& document = editor_.session.document();
  const auto* bend = shown_binding_ ? document.find_bend(*shown_binding_) : nullptr;
  if (!bend) return;
  const auto binding = *shown_binding_;
  for (const auto& [bone, depth] : bones) {
    const auto name = QString::fromStdString(std::string(document.name_of(bone)));
    // The canvas colors each Bone by its place in the binding.
    const auto index = std::size_t(std::ranges::find(bend->rig_binding.route, bone, &core::RigBindingBone::bone) -
                                   bend->rig_binding.route.begin());
    Row row{bone, name, depth};
    row.line = new QWidget(this);
    auto* box = new QHBoxLayout(row.line);
    box->setContentsMargins(depth * kIndent, 0, 0, 0);
    box->setSpacing(2);
    auto* swatch = new QLabel(row.line);
    swatch->setFixedSize(8, 8);
    swatch->setStyleSheet(QStringLiteral("background:%1;border-radius:4px;").arg(bone_color(index).name()));
    swatch->setToolTip(QStringLiteral("%1's color on the canvas").arg(name));
    box->addWidget(swatch);
    row.field = make_numeric_field(name, 100,
                                   {.object_name = QStringLiteral("RigBindingBoneInfluence_") + QString::fromStdString(std::string(bone.text())),
                                    .accessible_name = QStringLiteral("%1 influence").arg(name),
                                    .minimum = 0, .maximum = 100, .decimals = 1, .step = 1,
                                    .keyboard_tracking = false, .suffix = QStringLiteral("%")},
                                   row.line);
    row.field->setToolTip(QStringLiteral("How much %1 moves the bound artwork").arg(name));
    auto* field = row.field->editor();
    const core::AnimationPropertyAddress address{binding, core::rig_binding_bone_influence_property(bone)};
    row.key = component_key(editor_, QStringLiteral("Influence"),
                            [address] { return std::vector<core::AnimationPropertyAddress>{address}; }, changed_, failed_,
                            row.field, field);
    row.field->setLeadingWidget(row.key);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, binding, bone](double percent) {
      if (refreshing_ || !gesture_.begin("Bone Influence")) return;
      if (gesture_.check(editor_.drawing_layers.set_rig_bone_influence({{binding, bone}}, percent / 100))) preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
    field->setEditingCanceledCallback([this] { if (gesture_) gesture_.cancel(); });
    box->addWidget(row.field, 1);
    auto* select = new QToolButton(row.line);
    select->setObjectName(QStringLiteral("RigBindingSelectBone"));
    set_icon_button(select, u"crosshair", QStringLiteral("Select %1").arg(name), {16, 16});
    select->setAutoRaise(true);
    select->setAccessibleName(QStringLiteral("Select %1").arg(name));
    connect(select, &QToolButton::clicked, this, [this, bone] {
      if (const auto result = editor_.session.set_selection(bone); !result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    });
    box->addWidget(select);
    auto* remove = new QToolButton(row.line);
    remove->setObjectName(QStringLiteral("RigBindingRemoveBone"));
    set_icon_button(remove, u"x", QStringLiteral("Stop following %1 (the binding is captured again)").arg(name), {16, 16});
    remove->setAutoRaise(true);
    remove->setAccessibleName(QStringLiteral("Remove %1 from the binding").arg(name));
    connect(remove, &QToolButton::clicked, this, [this, binding, bone] {
      const auto* value = editor_.session.document().find_bend(binding);
      if (!value) return;
      std::vector<core::Uuid> next;
      for (const auto& other : value->rig_binding.route)
        if (other.bone != bone) next.push_back(other.bone);
      report(editor_.drawing_layers.set_rig_binding_bones(binding, std::move(next)));
    });
    box->addWidget(remove);
    rows_layout_->addWidget(row.line);
    rows_.push_back(row);
  }
}

void RigBindingBoneControls::refresh() {
  if (gesture_) return;
  const auto id = binding();
  const auto& document = editor_.session.document();
  const auto* bend = id ? document.find_bend(*id) : nullptr;
  const bool switched = id != shown_binding_;
  shown_binding_ = id;
  const auto bones = ordered_bones();
  const bool same = !switched && rows_.size() == bones.size() && std::ranges::equal(rows_, bones, [&](const Row& row, const auto& entry) {
    return row.bone == entry.first && row.depth == entry.second &&
           row.name == QString::fromStdString(std::string(document.name_of(row.bone)));
  });
  if (!same) rebuild(bones);
  refreshing_ = true;
  const auto& shown = editor_.session.displayed_document();
  const bool weighs = bend && bend->rig_binding.method != core::RigBindingMethod::curve_follow;
  for (auto& row : rows_) {
    const QSignalBlocker block(row.field->editor());
    show_component_numeric_mixed(*row.field->editor(), shown,
                                 {{*shown_binding_, core::rig_binding_bone_influence_property(row.bone)}}, 100.0);
    // Curve Follow keeps the values but does not apply them.
    row.field->setEnabled(weighs);
    row.key->refresh();
  }
  refreshing_ = false;
  empty_->setVisible(rows_.empty());
  setVisible(bend != nullptr);
}

}  // namespace vecto::ui::windows
