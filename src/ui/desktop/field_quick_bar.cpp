#include "field_quick_bar.hpp"

#include "../windows/effector_field_property_defaults.hpp"
#include "../windows/inspector_row_factory.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto_desktop {
namespace {

namespace core = vecto::core;
namespace ui = vecto::ui::windows;

std::vector<std::string_view> quick_properties(core::FieldKind kind) {
  using namespace core;
  switch (kind) {
    case FieldKind::linear:
    case FieldKind::radial: return {kFieldSizeX};
    case FieldKind::ellipse:
    case FieldKind::rectangle: return {kFieldSizeX, kFieldSizeY};
    case FieldKind::path: return {kFieldPathRadius, kFieldPathStart, kFieldPathEnd};
    case FieldKind::noise: return {kScalarNoiseFrequency, kScalarNoiseSeed, kScalarNoiseW};
    case FieldKind::random: return {kFieldRandomSeed};
    case FieldKind::index: return {kFieldIndexModulo, kFieldIndexSingleFull};
    case FieldKind::paint: return {kFieldPaintBlur};
    default: return {};
  }
}

QString caption(std::string_view id, std::optional<core::FieldKind> kind) {
  if (id == core::kFieldSizeX)
    return kind == core::FieldKind::radial ? QStringLiteral("Diameter") : QStringLiteral("Width");
  if (id == core::kFieldSizeY) return QStringLiteral("Height");
  if (id == core::kFieldDepth) return QStringLiteral("Depth");
  if (id == core::kFieldPathRadius) return QStringLiteral("Radius");
  if (id == core::kFieldPathStart) return QStringLiteral("Start");
  if (id == core::kFieldPathEnd) return QStringLiteral("End");
  if (id == core::kFieldPaintBlur) return QStringLiteral("Blur");
  if (id == core::kScalarNoiseFrequency) return QStringLiteral("Frequency");
  if (id == core::kScalarNoiseSeed || id == core::kFieldRandomSeed) return QStringLiteral("Seed");
  return {};
}

}  // namespace

struct FieldQuickBar::State final {
  FieldQuickBar& bar;
  core::EditorServices& editor;
  std::function<void()> changed, preview;
  std::function<void(QString)> failed;
  ui::InspectorRefresh refresh;
  ui::EditGesture edit;
  ui::InspectorRowFactory rows;
  QWidget* fields{};
  QHBoxLayout* fields_row{};

  State(FieldQuickBar& owner, core::EditorServices& services, std::function<void()> committed,
        std::function<void()> previewed, std::function<void(QString)> failure)
      : bar(owner), editor(services), changed(std::move(committed)), preview(std::move(previewed)),
        failed(std::move(failure)),
        edit(editor, [this](QString message) { failed(std::move(message)); },
             [this](const core::ActionResult& result) {
               if (!result.ok) failed(QString::fromStdString(result.message));
               QTimer::singleShot(0, &bar, [this] { changed(); });
             }),
        rows(editor, refresh, edit,
             {.number_row = QStringLiteral("FieldQuickRow_"), .number_field = QStringLiteral("FieldQuick_"),
              .check = QStringLiteral("FieldQuick_"), .choice = {}, .label = {},
              .stream = "Edit Field", .color = "Edit Field", .edit = "Edit Field", .reset = "Reset Field",
              .caption_names = true, .commit_before_key = true},
             [this](std::string_view id) {
               const auto primary = editor.session.inspected_selection().primary;
               const auto* field = primary ? editor.session.displayed_document().find_field(*primary) : nullptr;
               return ui::effector_field_default_value(id, {}, field ? std::optional{field->kind} : std::nullopt);
             }, [this] { changed(); }, [this] { preview(); },
             [this](QString message) { failed(std::move(message)); }) {}

  void sync(bool available) {
    const auto& selection = editor.session.selection();
    const auto& document = editor.session.displayed_document();
    const bool fields_selected = available && !selection.ordered.empty() &&
        selection == editor.session.inspected_selection() &&
        std::ranges::all_of(selection.ordered, [&](const auto& id) { return document.find_field(id); });
    bar.setVisible(fields_selected);
    if (!fields_selected || (edit && editor.session.transaction_active())) return;
    edit.release();

    const auto first_kind = document.find_field(selection.ordered.front())->kind;
    std::optional<core::FieldKind> common_kind = first_kind;
    auto properties = quick_properties(first_kind);
    for (const auto& id : selection.ordered) {
      const auto kind = document.find_field(id)->kind;
      if (kind != first_kind) common_kind.reset();
      const auto eligible = quick_properties(kind);
      std::erase_if(properties, [&](auto property) { return std::ranges::find(eligible, property) == eligible.end(); });
    }
    // Depth joins Width and Height once something reads every selected box or ellipsoid in 3D.
    const bool read_in_3d = std::ranges::all_of(selection.ordered, [&](const auto& id) {
      const auto kind = document.find_field(id)->kind;
      return (kind == core::FieldKind::ellipse || kind == core::FieldKind::rectangle) && core::field_read_in_3d(document, id);
    });
    if (read_in_3d) properties.push_back(core::kFieldDepth);
    properties.push_back(core::kFieldInvert);
    static constexpr std::array<std::string_view, 2> prefixes{"field.", "scalar_noise."};
    auto descriptors = editor.properties.common_properties({}, prefixes);
    std::erase_if(descriptors, [&](const auto& descriptor) {
      return std::ranges::find(properties, descriptor.id) == properties.end();
    });
    std::ranges::sort(descriptors, [&](const auto& a, const auto& b) {
      return std::ranges::find(properties, a.id) < std::ranges::find(properties, b.id);
    });
    // Captions depend on kind; sampled numeric values do not change structure.
    const std::vector<std::string> structure{common_kind ? std::string(core::field_kind_name(*common_kind)) : "mixed",
        read_in_3d ? "3d" : "2d"};
    if (refresh.update(editor, std::move(descriptors), structure, true)) {
      ui::InspectorRefresh::refresh_animation(fields);
      return;
    }
    while (auto* item = fields_row->takeAt(0)) {
      if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
      delete item;
    }
    for (const auto& descriptor : refresh.properties()) {
      QWidget* widget{};
      if (descriptor.type == core::PropertyType::boolean) {
        widget = rows.check(descriptor, fields);
      } else {
        widget = rows.number(descriptor, fields, caption(descriptor.id, common_kind));
        widget->setFixedWidth(152);
      }
      fields_row->addWidget(widget);
      widget->show();
    }
    fields_row->activate();
    fields->updateGeometry();
  }
};

FieldQuickBar::FieldQuickBar(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void()> preview, std::function<void(QString)> failed,
                           std::function<void()> remap, QWidget* parent)
    : QScrollArea(parent),
      state_(std::make_unique<State>(*this, editor, std::move(changed), std::move(preview), std::move(failed))) {
  setObjectName(QStringLiteral("FieldQuickContext"));
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new QWidget(this);
  auto* row = new QHBoxLayout(body);
  row->setContentsMargins(8, 4, 8, 4);
  row->setSpacing(8);
  row->setSizeConstraint(QLayout::SetMinimumSize);
  row->addWidget(new QLabel(QStringLiteral("Field"), body));
  state_->fields = new QWidget(body);
  state_->fields_row = new QHBoxLayout(state_->fields);
  state_->fields_row->setContentsMargins(0, 0, 0, 0);
  state_->fields_row->setSpacing(8);
  row->addWidget(state_->fields);
  auto* remap_button = new QPushButton(QStringLiteral("Remap…"), body);
  remap_button->setObjectName(QStringLiteral("FieldQuickRemap"));
  remap_button->setToolTip(QStringLiteral("Open the selected Fields’ Remap controls in Attributes"));
  connect(remap_button, &QPushButton::clicked, this, [this, remap = std::move(remap)] {
    state_->edit.commit();
    remap();
  });
  row->addWidget(remap_button);
  row->addStretch(1);
  setWidget(body);
  hide();
}

FieldQuickBar::~FieldQuickBar() {
  state_->refresh.reset();
  delete takeWidget();
}

void FieldQuickBar::sync(bool available) { state_->sync(available); }

}  // namespace vecto_desktop
