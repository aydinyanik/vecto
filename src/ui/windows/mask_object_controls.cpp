#include "mask_object_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "cryptomatte_matte_list.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {

// A new Mask's value, for Reset to Default.
std::optional<core::PropertyValue> mask_default(std::string_view id) {
  const core::MaskObjectIntent mask;
  if (id == core::kMaskObjectOperation) return std::string(core::mask_enum_name(mask.mask.operation));
  if (id == core::kMaskObjectInterpretation) return std::string(core::mask_enum_name(mask.mask.interpretation));
  if (id == core::kMaskObjectStage) return std::string(core::mask_enum_name(mask.mask.stage));
  if (id == core::kMaskObjectFollow) return std::string(core::mask_follow_name(mask.follow));
  if (id == core::kMaskObjectInvert) return mask.mask.invert;
  if (id == core::kMaskObjectPremultiplied) return mask.mask.premultiplied;
  if (id == core::kMaskObjectStrength) return mask.mask.strength;
  if (id == core::kMaskObjectFeather) return mask.mask.feather;
  if (id == core::kMaskObjectMattes) return std::string{};
  return std::nullopt;
}

// What a Mask masks: its parent's output, or one FX, FX Group, Fill or Stroke.
QString target_text(const core::Document& document, const core::MaskObjectIntent& mask) {
  if (!mask.parent) return QStringLiteral("Everything behind it (the objects before it at the top level)");
  const auto owner = QString::fromStdString(std::string(document.name_of(*mask.parent)));
  if (const auto* group = document.find_group(*mask.parent); group && group->filter_layer && !mask.component)
    return QStringLiteral("Where the FX of %1 show (what lies behind stays)").arg(owner);
  if (!mask.component) return QStringLiteral("%1 output").arg(owner);
  if (const auto* appearance = document.appearance.appearance_of(*mask.parent))
    for (const auto& tag_id : appearance->style_tags) {
      const auto* tag = document.appearance.find_style_tag(tag_id);
      const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
      if (!definition) continue;
      if (const auto entry = std::ranges::find(definition->entries, *mask.component, &core::AppearanceEntry::id);
          entry != definition->entries.end())
        return QStringLiteral("%1 %2").arg(owner, entry->kind == core::AppearanceEntryKind::fill
            ? QStringLiteral("Fill") : QStringLiteral("Stroke"));
      if (const auto effect = std::ranges::find(definition->effects, *mask.component, &core::EffectEntry::id);
          effect != definition->effects.end())
        return QStringLiteral("%1 FX %2").arg(owner, effect->type == core::EffectType::group
            ? QString::fromStdString(effect->group_name)
            : [&] { const auto name = core::effect_type_display_name(effect->type);
                    return QString::fromUtf8(name.data(), qsizetype(name.size())); }());
    }
  return QStringLiteral("A deleted FX of %1 (the Mask is inactive)").arg(owner);
}

}  // namespace

MaskObjectControls::MaskObjectControls(core::EditorServices& editor, std::function<void()> changed,
                                       std::function<void()> preview, std::function<void(QString)> failed,
                                       QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("MaskField_"), .number_field = QStringLiteral("Mask_"),
             .check = QStringLiteral("Mask_"), .choice = QStringLiteral("Mask_"), .label = {},
             .stream = "Edit Mask", .color = "Edit Mask", .edit = "Edit Mask", .reset = "Reset Mask Attribute"},
            [](std::string_view id) { return mask_default(id); },
            [this] { changed_(); },
            [this] { preview_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("MaskObjectControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  outer->addWidget(new AttributeGroupTitle(QStringLiteral("Target"), this));
  target_ = new QLabel(this);
  target_->setObjectName(QStringLiteral("MaskTarget"));
  target_->setWordWrap(true);
  outer->addWidget(target_);
  // Target commands sit with the read-only target description; settings follow.
  auto* actions = new QHBoxLayout;
  actions->setContentsMargins(0, 0, 0, 0);
  outer->addLayout(actions);
  auto* show_source_slot = new QVBoxLayout;
  show_source_slot->setContentsMargins(0, 0, 0, 0);
  outer->addLayout(show_source_slot);
  outer->addWidget(new AttributeGroupTitle(QStringLiteral("Mask"), this));
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  outer->addWidget(body_);
  // Cryptomatte Masks: every object of their layer, checked when matted.
  matte_list_ = new CryptomatteMatteList(editor_, [this] { changed_(); },
      [this](QString message) { failed_(std::move(message)); }, this);
  outer->addWidget(matte_list_);
  show_source_ = new QCheckBox(QStringLiteral("Show Source"), this);
  show_source_->setObjectName(QStringLiteral("MaskShowSource"));
  bind_attribute_help(show_source_, "MaskShowSource");
  show_source_slot->addWidget(show_source_);
  connect(show_source_, &QCheckBox::clicked, this, [this](bool checked) {
    finish(editor_.masks.set_source_visible(selected_masks(), checked));
  });
  select_source_ = new QPushButton(QStringLiteral("Select source"), this);
  select_source_->setObjectName(QStringLiteral("MaskSelectSource"));
  bind_attribute_help(select_source_, "MaskSelectSource");
  make_unique_ = new QPushButton(QStringLiteral("Make Unique"), this);
  make_unique_->setObjectName(QStringLiteral("MaskMakeUnique"));
  make_unique_->setToolTip(QStringLiteral("Give the linked Masks their own copy of the shared settings and Mask FX."));
  actions->addWidget(select_source_);
  actions->addWidget(make_unique_);
  actions->addStretch(1);
  outer->addStretch(1);
  connect(select_source_, &QPushButton::clicked, this, [this] {
    std::vector<core::Uuid> sources;
    const auto& document = editor_.session.document();
    for (const auto& id : selected_masks())
      if (const auto source = core::mask_settings_owner(document, *document.masks.find(id)).source;
          source && std::ranges::find(sources, *source) == sources.end()) sources.push_back(*source);
    for (auto& source : sources) if (const auto* branch = document.find_fx_branch_source(source)) source = branch->owner;
    if (!sources.empty()) finish(editor_.session.set_selection(sources));
  });
  connect(make_unique_, &QPushButton::clicked, this, [this] { finish(editor_.masks.make_unique(selected_masks())); });
}

std::vector<core::Uuid> MaskObjectControls::selected_masks() const {
  std::vector<core::Uuid> masks;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (editor_.session.document().masks.find(id)) masks.push_back(id);
  return masks;
}

void MaskObjectControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void MaskObjectControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  edit_.release();
  const auto& document = editor_.session.document();
  const auto masks = selected_masks();
  QStringList targets;
  bool linked = false;
  for (const auto& id : masks) {
    const auto& mask = *document.masks.find(id);
    linked = linked || mask.link.has_value();
    const auto text = target_text(document, mask);
    if (!targets.contains(text)) targets.push_back(text);
  }
  target_->setText(targets.isEmpty() ? QString{} : QStringLiteral("Masks: ") + targets.join(QStringLiteral(", ")) +
      (linked ? QStringLiteral("\nLinked: Source, Stage, Interpretation, Invert, Feather and Mask FX are shared.")
              : QString{}));
  make_unique_->setVisible(linked);
  {
    const QSignalBlocker blocker(show_source_);
    const auto shown = editor_.masks.source_visible(masks);
    const bool branch = std::ranges::any_of(masks, [&](const auto& id) {
      const auto source = core::mask_settings_owner(document, *document.masks.find(id)).source;
      return source && document.find_fx_branch_source(*source);
    });
    show_source_->setEnabled(!branch);
    show_source_->setTristate(!shown);
    show_source_->setCheckState(!shown ? Qt::PartiallyChecked : *shown ? Qt::Checked : Qt::Unchecked);
  }
  static constexpr std::array<std::string_view, 1> prefixes{"mask."};
  matte_list_->refresh(masks);
  // The Mattes row belongs to Cryptomatte Masks only.
  const auto show_mattes = [this] {
    // Rows being replaced are still children until deleted; only the laid-out one has a row.
    for (auto* field : body_->findChildren<QWidget*>(QString::fromUtf8(core::kMaskObjectMattes.data(),
                                                                       qsizetype(core::kMaskObjectMattes.size()))))
      if (form_->indexOf(field) >= 0) form_->setRowVisible(field, matte_list_->isVisibleTo(this));
  };
  if (refresh_.update(editor_, editor_.properties.common_properties({}, prefixes), {}, true)) {
    InspectorRefresh::refresh_animation(body_);
    show_mattes();
    return;
  }
  while (form_->count() > 0) {
    auto* item = form_->takeAt(0);
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  for (const auto& descriptor : refresh_.properties()) {
    if (descriptor.id == core::kMaskObjectSource) {
      auto* field = rows_.reference(descriptor, body_);
      form_->addRow(rows_.label(QString::fromStdString(descriptor.label), field, descriptor), field);
      continue;
    }
    if (descriptor.id == core::kMaskObjectMattes) {
      rows_.add_text(*form_, descriptor);
      continue;
    }
    rows_.add_row(*form_, descriptor);
  }
  show_mattes();
}

}  // namespace vecto::ui::windows
