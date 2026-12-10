#include "mask_quick_bar.hpp"
#include "../windows/attribute_help.hpp"

#include "vecto/core/mask_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <array>

namespace vecto_desktop {
namespace {

namespace core = vecto::core;

std::optional<core::PropertyValue> quick_default(std::string_view id) {
  const core::MaskObjectIntent mask;
  if (id == core::kMaskObjectOperation) return std::string(core::mask_enum_name(mask.mask.operation));
  if (id == core::kMaskObjectInvert) return mask.mask.invert;
  if (id == core::kMaskObjectStrength) return mask.mask.strength;
  if (id == core::kMaskObjectFeather) return mask.mask.feather;
  return std::nullopt;
}

}  // namespace

MaskQuickBar::MaskQuickBar(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                           std::function<void(QString)> failed, QWidget* parent)
    : QFrame(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("MaskQuickField_"), .number_field = QStringLiteral("MaskQuick_"),
             .check = QStringLiteral("MaskQuick_"), .choice = QStringLiteral("MaskQuick_"), .label = {},
             .stream = "Edit Mask", .color = "Edit Mask", .edit = "Edit Mask", .reset = "Reset Mask Attribute",
             .caption_names = true},
            [](std::string_view id) { return quick_default(id); },
            [this] { changed_(); },
            [this] { preview_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("MaskQuickContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  row_ = new QHBoxLayout(this);
  row_->setContentsMargins(8, 2, 8, 2);
  row_->setSpacing(7);
  row_->addWidget(new QLabel(QStringLiteral("Mask"), this));
  fields_ = new QWidget(this);
  fields_row_ = new QHBoxLayout(fields_);
  fields_row_->setContentsMargins(0, 0, 0, 0);
  fields_row_->setSpacing(7);
  row_->addWidget(fields_);
  scope_ = new QComboBox(this);
  scope_->setObjectName(QStringLiteral("MaskQuickScope"));
  scope_->setAccessibleName(QStringLiteral("Mask display scope"));
  scope_->setToolTip(QStringLiteral("Show this Mask alone, or the combined result of all Masks on the same target."));
  scope_->addItem(QStringLiteral("This Mask"), false);
  scope_->addItem(QStringLiteral("All Masks"), true);
  row_->addWidget(scope_);
  connect(scope_, &QComboBox::activated, this, [this](int index) {
    editor_.masks.set_combined(scope_->itemData(index).toBool());
    changed_();
  });
  display_ = new QComboBox(this);
  display_->setObjectName(QStringLiteral("MaskQuickDisplay"));
  display_->setAccessibleName(QStringLiteral("Mask display"));
  vecto::ui::windows::bind_attribute_help(display_, "MaskQuickDisplay");
  display_->addItem(QStringLiteral("Heat Map"), int(core::MaskDisplay::heat_map));
  display_->addItem(QStringLiteral("Greyscale"), int(core::MaskDisplay::greyscale));
  display_->addItem(QStringLiteral("Spectrum"), int(core::MaskDisplay::spectrum));
  display_->addItem(QStringLiteral("ID Colors"), int(core::MaskDisplay::id_colors));
  row_->addWidget(display_);
  connect(display_, &QComboBox::activated, this, [this](int index) {
    editor_.masks.set_display(static_cast<core::MaskDisplay>(display_->itemData(index).toInt()));
    changed_();
  });
  show_source_ = new QCheckBox(QStringLiteral("Show Source"), this);
  show_source_->setObjectName(QStringLiteral("MaskQuickShowSource"));
  show_source_->setToolTip(QStringLiteral("Show the source object as ordinary artwork too. Hidden, it still supplies the Mask."));
  row_->addWidget(show_source_);
  connect(show_source_, &QCheckBox::clicked, this, [this](bool checked) {
    std::vector<core::Uuid> masks;
    for (const auto& id : editor_.session.selection().ordered)
      if (editor_.session.document().masks.find(id)) masks.push_back(id);
    const auto result = editor_.masks.set_source_visible(masks, checked);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  });
  select_source_ = new QPushButton(QStringLiteral("Select Source"), this);
  select_source_->setObjectName(QStringLiteral("MaskQuickSelectSource"));
  select_source_->setToolTip(QStringLiteral("Select the objects these Masks read."));
  row_->addWidget(select_source_);
  connect(select_source_, &QPushButton::clicked, this, [this] {
    const auto& document = editor_.session.document();
    std::vector<core::Uuid> sources;
    for (const auto& id : editor_.session.selection().ordered)
      if (const auto* mask = document.masks.find(id))
        if (const auto source = core::mask_settings_owner(document, *mask).source;
            source && std::ranges::find(sources, *source) == sources.end()) sources.push_back(*source);
    if (sources.empty()) return;
    const auto result = editor_.session.set_selection(sources);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  });
  hide();
}

void MaskQuickBar::sync() {
  const auto& selected = editor_.session.selection().ordered;
  const bool masks = editor_.masks.mask_mode() && !selected.empty() &&
      std::ranges::all_of(selected, [&](const core::Uuid& id) { return editor_.session.document().masks.find(id); });
  setVisible(masks);
  if (!masks) return;
  {
    const QSignalBlocker blocker(display_);
    display_->setCurrentIndex(std::max(0, display_->findData(int(editor_.masks.display()))));
    const QSignalBlocker scope_blocker(scope_);
    scope_->setCurrentIndex(editor_.masks.combined() ? 1 : 0);
    const QSignalBlocker source_blocker(show_source_);
    const auto shown = editor_.masks.source_visible(selected);
    show_source_->setTristate(!shown);
    show_source_->setCheckState(!shown ? Qt::PartiallyChecked : *shown ? Qt::Checked : Qt::Unchecked);
  }
  if (edit_ && editor_.session.transaction_active()) return;
  edit_.release();
  static constexpr std::array<std::string_view, 1> prefixes{"mask."};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  std::erase_if(descriptors, [](const core::PropertyDescriptor& descriptor) {
    return descriptor.id != core::kMaskObjectOperation && descriptor.id != core::kMaskObjectInvert &&
           descriptor.id != core::kMaskObjectStrength && descriptor.id != core::kMaskObjectFeather;
  });
  if (refresh_.update(editor_, std::move(descriptors), {}, true)) {
    vecto::ui::windows::InspectorRefresh::refresh_animation(fields_);
    return;
  }
  while (auto* item = fields_row_->takeAt(0)) {
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  // Fields added to a visible strip are otherwise shown by a queued event, after the
  // window has already sized the strip without them.
  std::vector<QWidget*> added;
  for (const auto& descriptor : refresh_.properties()) {
    if (descriptor.id == core::kMaskObjectOperation) {
      auto* combo = rows_.choice(descriptor, fields_, {}, {}, QStringLiteral("Combine"));
      auto* label = rows_.label(QStringLiteral("Combine"), combo, descriptor);
      fields_row_->addWidget(label);
      fields_row_->addWidget(combo);
      added.insert(added.end(), {label, combo});
    } else if (descriptor.id == core::kMaskObjectInvert) {
      // Box then caption, like the other quick-settings checkboxes.
      auto* invert = rows_.check(descriptor, fields_, QStringLiteral("Invert"));
      fields_row_->addWidget(invert);
      added.push_back(invert);
    } else {
      auto* field = rows_.number(descriptor, fields_);
      field->setFixedWidth(150);
      fields_row_->addWidget(field);
      added.push_back(field);
    }
  }
  for (auto* widget : added) widget->show();
  fields_row_->activate();
  row_->activate();
  updateGeometry();
}

}  // namespace vecto_desktop
