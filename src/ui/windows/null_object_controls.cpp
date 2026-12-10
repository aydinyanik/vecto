#include "image_sequence_controls.hpp"
#include "null_object_controls.hpp"
#include "attribute_group_header.hpp"

#include "vecto/core/group_intent.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/render_pass_placement.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>
#include <string>

namespace vecto::ui::windows {
namespace {

// A new Null's value, for Reset to Default.
std::optional<core::PropertyValue> null_default(std::string_view id) {
  if (id == core::kGroupBlendMath) return std::string(core::group_blend_math_name(core::GroupIntent{}.blend_math));
  const core::NullDisplayIntent display;
  if (id == core::kNullShape) return std::string(core::null_shape_name(display.shape));
  if (id == core::kNullValue) return std::string(core::null_value_name(display.value));
  if (id == core::kNullColor) return display.color;
  if (id == core::kNullFill) return display.fill;
  for (const auto& spec : core::kNullDisplayNumbers)
    if (spec.id == id) return display.*spec.member;
  return std::nullopt;
}

}  // namespace

NullObjectControls::NullObjectControls(core::EditorServices& editor, std::function<void()> changed,
                                       std::function<void()> preview, std::function<void(QString)> failed,
                                       QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("NullField_"), .number_field = QStringLiteral("Null_"),
             .check = QStringLiteral("Null_"), .choice = QStringLiteral("Null_"), .label = {},
             .stream = "Edit Rig Shape", .color = "Edit Rig Shape Color", .edit = "Edit Rig Shape",
             .reset = "Reset Rig Shape Attribute"},
            [this](std::string_view id) -> std::optional<core::PropertyValue> {
              // A control's value resets to its Neutral, read from the primary Null.
              if (id == core::kNullControlX || id == core::kNullControlY) {
                const auto& session = editor_.session;
                const auto* display = session.selection().primary
                    ? core::null_display_of(session.displayed_document(), *session.selection().primary) : nullptr;
                if (display) return id == core::kNullControlX ? display->neutral_x : display->neutral_y;
              }
              return null_default(id);
            },
            [this] { changed_(); },
            [this] { preview_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("NullObjectControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  // A Live Fill bakes its region and fills into ordinary paths, as its context menu does.
  live_fill_ = new QWidget(this);
  auto* live = new QVBoxLayout(live_fill_);
  live->setContentsMargins(4, 0, 4, 4);
  live->addWidget(new AttributeGroupTitle(QStringLiteral("Live Fill"), live_fill_));
  auto* live_row = new QHBoxLayout;
  live_row->setContentsMargins(0, 0, 0, 0);
  auto* expand = new QPushButton(QStringLiteral("Expand Live Fill"), live_fill_);
  expand->setObjectName(QStringLiteral("NullExpandLiveFill"));
  connect(expand, &QPushButton::clicked, this, [this] {
    std::vector<core::Uuid> fills;
    for (const auto& id : editor_.session.inspected_selection().ordered)
      if (const auto* group = editor_.session.document().find_group(id); group && group->live_paint) fills.push_back(id);
    const auto result = editor_.paint_layers.expand_live_paint(fills);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else QTimer::singleShot(0, this, [this] { changed_(); });
  });
  live_row->addWidget(expand);
  live_row->addStretch(1);
  live->addLayout(live_row);
  live_fill_->hide();
  outer->addWidget(live_fill_);
  outer->addWidget(body_);
  // A Render Passes group (PASS-001) can return to one image of its EXR's beauty pass.
  render_passes_ = new QWidget(this);
  auto* passes = new QVBoxLayout(render_passes_);
  passes->setContentsMargins(4, 0, 4, 4);
  passes->addWidget(new AttributeGroupTitle(QStringLiteral("Render Passes"), render_passes_));
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  auto* beauty = new QPushButton(QStringLiteral("Beauty Pass Only"), render_passes_);
  beauty->setObjectName(QStringLiteral("RenderPassesBeautyOnly"));
  connect(beauty, &QPushButton::clicked, this, [this] {
    if (!single_pass_) return;
    const auto result = single_pass_(editor_.session.inspected_selection().ordered);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else QTimer::singleShot(0, this, [this] { changed_(); });
  });
  row->addWidget(beauty);
  row->addStretch(1);
  passes->addLayout(row);
  render_passes_->hide();
  outer->addWidget(render_passes_);
  note_ = new QLabel(QStringLiteral(
      "A canvas control for rigging: click it to select the Null; drag a Slider or 2D Region handle to change "
      "its value. Shown while View › Helpers is on; never rendered or exported."), this);
  note_->setObjectName(QStringLiteral("NullRigShapeNote"));
  note_->setWordWrap(true);
  note_->setContentsMargins(4, 0, 4, 0);
  note_->setForegroundRole(QPalette::PlaceholderText);
  outer->addWidget(note_);
  outer->addStretch(1);
}

bool NullObjectControls::shown(std::string_view id) {
  if (id == core::kNullShape || id == core::kGroupBlendMath) return true;
  const auto shape = refresh_.layout_value(core::kNullShape);
  const auto* name = shape ? std::get_if<std::string>(&*shape) : nullptr;
  if (!name) return true;
  const auto parsed = core::parse_null_shape(*name);
  if (parsed == core::NullShape::none) return false;
  const bool numeric = parsed == core::NullShape::numeric;
  if (id == core::kNullValue || id == core::kNullDecimals) return numeric;
  if (id == core::kNullFill) return !numeric;
  // Slider rows are the X axis; a 2D Region adds Y.
  const bool region = parsed == core::NullShape::region;
  if (id == core::kNullControlY || id == core::kNullMinimumY || id == core::kNullMaximumY || id == core::kNullNeutralY)
    return region;
  if (id == core::kNullControlX || id == core::kNullMinimumX || id == core::kNullMaximumX || id == core::kNullNeutralX ||
      id == core::kNullStep)
    return region || parsed == core::NullShape::slider;
  return true;
}

void NullObjectControls::set_sequence_controls(ImageSequenceControls* controls) {
  sequence_ = controls;
  render_passes_->layout()->addWidget(controls);
}

void NullObjectControls::refresh_render_passes() {
  if (sequence_) sequence_->refresh();
  const auto& selection = editor_.session.inspected_selection().ordered;
  const auto& document = editor_.session.document();
  render_passes_->setVisible(single_pass_ && !selection.empty() && std::ranges::all_of(selection, [&](const core::Uuid& id) {
    return !core::render_pass_group_images(document, id).empty(); }));
}

void NullObjectControls::refresh_live_fill() {
  const auto& document = editor_.session.document();
  live_fill_->setVisible(std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const core::Uuid& id) {
    const auto* group = document.find_group(id);
    return group && group->live_paint;
  }));
}

void NullObjectControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  refresh_render_passes();
  refresh_live_fill();
  // History or navigation may have completed a transaction outside this page.
  edit_.release();
  static constexpr std::array<std::string_view, 2> prefixes{core::kNullDisplayPrefix, core::kGroupBlendMath};
  const bool values_only = refresh_.update(editor_, editor_.properties.common_properties({}, prefixes), {}, true);
  // The note explains a chosen Rig Shape; with Shape None there is nothing on the canvas to explain.
  const auto shape = refresh_.layout_value(core::kNullShape);
  const auto* shape_name = shape ? std::get_if<std::string>(&*shape) : nullptr;
  note_->setVisible(!shape_name || core::parse_null_shape(*shape_name) != core::NullShape::none);
  if (values_only) {
    InspectorRefresh::refresh_animation(body_);
    return;
  }
  while (form_->count() > 0) {
    auto* item = form_->takeAt(0);
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  // Display, Control and Range rows under their headings; each heading once.
  const auto group = [](std::string_view id) {
    if (id == core::kGroupBlendMath) return 3;
    if (id == core::kNullValue || id == core::kNullDecimals || id == core::kNullControlX || id == core::kNullControlY)
      return 1;
    if (id == core::kNullMinimumX || id == core::kNullMaximumX || id == core::kNullMinimumY ||
        id == core::kNullMaximumY || id == core::kNullNeutralX || id == core::kNullNeutralY || id == core::kNullStep)
      return 2;
    return 0;
  };
  static constexpr std::array<const char*, 4> titles{"Display", "Control", "Range and Neutral", "Compositing"};
  std::array<bool, 4> titled{};
  for (const auto& descriptor : refresh_.properties()) {
    if (!shown(descriptor.id)) continue;
    if (const auto index = group(descriptor.id); !titled[index]) {
      titled[index] = true;
      form_->addRow(new AttributeGroupTitle(QString::fromLatin1(titles[index]), body_));
    }
    rows_.add_row(*form_, descriptor);
  }
}

}  // namespace vecto::ui::windows
