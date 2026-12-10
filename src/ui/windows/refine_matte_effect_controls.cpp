#include "refine_matte_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "matte_model_install.hpp"
#include "mixed_value_widgets.hpp"
#include "fx_source_picker.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
namespace {
QWidget* labeled_row(QWidget* parent, const QString& caption, QWidget* field) {
  auto* row = new QWidget(parent); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  field->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(field);
  layout->addWidget(label); layout->addWidget(field, 1);
  return row;
}
} // namespace
template <class T, std::size_t N>
void RefineMatteEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::RefineMatteSettings::* member, std::optional<T> core::RefineMattePatch::* edit, const char* tip) {
  const std::string id = std::string("refine_matte.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Refine Matte ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this, edit](T value) {
    core::RefineMattePatch patch; patch.*edit = value;
    core::EffectProperties properties; properties.refine_matte = patch; apply(properties);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::RefineMatteSettings{}.*member, submit);
  layout_->addWidget(labeled_row(this, caption, combo));
}
// Scribbles segment with the optional AI model when installed, else by color.
void RefineMatteEffectControls::add_segmentation_status() {
  auto* row = new QWidget(this); row->setObjectName("RefineMatteSegmentation");
  auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Segmentation"), row);
  auto* status = new QLabel(row); status->setObjectName("RefineMatteSegmentationStatus");
  auto* install = new QPushButton(QStringLiteral("Install AI…"), row); install->setObjectName("RefineMatteInstallSegmentation");
  install->setToolTip(QStringLiteral("Download SAM 2.1 Small (about 183 MB), which finds whole subjects from a few "
                                     "strokes even where foreground and background share colors."));
  layout->addWidget(caption); layout->addWidget(status, 1); layout->addWidget(install);
  updates_.push_back([row, status, install](const Entries& entries) {
    row->setVisible(std::ranges::any_of(entries, [](const auto& t) { return t.settings.hints == core::RefineMatteHints::scribbles; }));
    const bool ai = matte_segmentation_model_available();
    status->setText(ai ? QStringLiteral("AI (SAM 2.1)") : QStringLiteral("By color"));
    status->setToolTip(ai ? QStringLiteral("Scribbles find the subject with the installed SAM 2.1 model.")
                          : QStringLiteral("Scribbles find the subject by color. Install the AI model for busy backgrounds."));
    install->setVisible(!ai);
  });
  connect(install, &QPushButton::clicked, this, [this] {
    install_matte_segmentation_model_interactively(this, [guard = QPointer<RefineMatteEffectControls>(this)](bool installed) {
      if (!guard) return;
      if (installed) {
        // Masks are keyed by the segmenter generation; re-evaluate the owners to renew them.
        const auto& document = guard->editor_.session.document();
        for (const auto& t : guard->targets())
          for (const auto& owner : document.appearance.style_owners(t.selection.definition)) guard->editor_.images.video_frame_ready(owner);
      }
      guard->refresh(); guard->changed_();
    });
  });
  layout_->addWidget(row);
}
void RefineMatteEffectControls::add_picker(bool keep, const char* tip) {
  const std::string id(keep ? core::kRefineMatteKeepSource : core::kRefineMatteRemoveSource);
  const auto label = keep ? QStringLiteral("Keep") : QStringLiteral("Remove");
  auto* field = make_fx_source_picker(editor_, this, QString::fromStdString(id), label,
      keep?&core::EffectProperties::refine_matte_keep:&core::EffectProperties::refine_matte_remove,
      [this](const auto& p) { apply(p); });
  field->setToolTip(tip); bind(field, id);
  updates_.push_back([field, keep](const Entries& entries) {
    const auto first = keep ? entries.front().keep : entries.front().remove;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return (keep ? t.keep : t.remove) != first; }));
  });
  layout_->addWidget(labeled_row(this, label, field));
  using S = core::RefineMatteSettings; using P = core::RefineMattePatch;
  const std::array<std::string_view,2> channels{"Alpha","Luminance"};
  add_choice(keep?"Keep Channel":"Remove Channel",keep?"keep_luminance":"remove_luminance",channels,
      keep?&S::keep_luminance:&S::remove_luminance,keep?&P::keep_luminance:&P::remove_luminance,
      "Alpha uses source transparency. Luminance uses linear-light brightness multiplied by coverage; black gives no hint and white gives full coverage.");
  const auto invert_member = keep?&S::invert_keep:&S::invert_remove;
  const auto invert_patch = keep?&P::invert_keep:&P::invert_remove;
  auto* invert = new MixedStateCheckBox(keep?"Invert Keep":"Invert Remove",this,false);
  bind(invert,keep?"refine_matte.invert_keep":"refine_matte.invert_remove");
  updates_.push_back([invert,invert_member](const Entries& entries) {
    const bool value = entries.front().settings.*invert_member;
    const bool mixed = std::ranges::any_of(entries,[&](const auto& target) { return target.settings.*invert_member != value; });
    const QSignalBlocker blocker(invert); invert->setCheckState(mixed?Qt::PartiallyChecked:value?Qt::Checked:Qt::Unchecked);
  });
  connect(invert,&QCheckBox::checkStateChanged,this,[this,invert_patch](Qt::CheckState state) {
    if (refreshing_ || state==Qt::PartiallyChecked) return;
    P patch; patch.*invert_patch=state==Qt::Checked; core::EffectProperties p; p.refine_matte=patch; apply(p);
  });
  layout_->addWidget(invert);
}
RefineMatteEffectControls::RefineMatteEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("RefineMatteEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  add_picker(true,
      "What to keep: a spatial Field (paint one with the Paint Field brush) or a drawn object or Drawing Layer. "
      "In Rough Outline it loosely covers the subject; in Scribbles it marks areas that are certainly foreground.");
  add_picker(false,
      "Optional areas that are certainly background, as a spatial Field or drawn object. Remove wins over Keep.");
  add_choice("Hints", "hints", core::refine_matte_hints_labels, &core::RefineMatteSettings::hints,
      &core::RefineMattePatch::hints,
      "Rough Outline solves only the Edge Band around Keep's outline, which suits a loose cutout of the subject. "
      "Scribbles finds the whole subject a few strokes inside and outside point at, then solves the Edge Band "
      "around it.");
  add_segmentation_status();
  add_choice("View", "view", core::refine_matte_view_labels, &core::RefineMatteSettings::view,
      &core::RefineMattePatch::view,
      "Final shows the cutout. Matte shows the solved alpha in grayscale. Trimap shows certain foreground "
      "(white), certain background (black) and the solved region (gray), which helps when placing hints.");
  // Hints is the shared FX page title; the solver settings form the Refinement group.
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Refinement"), this));
  std::vector<QWidget*> rows;
  constexpr std::array tips{
      "Width of the uncertain border that is solved around Keep's outline (Rough Outline) or the found subject "
      "(Scribbles), in local units. Make it wide enough to cover hair and other soft detail. Supports spatial Fields.",
      "How smoothly alpha follows color. Low values keep the finest strands; higher values reduce noise and "
      "blotches where foreground and background colors are similar. Supports spatial Fields.",
      "Removes the background color mixed into semi-transparent edges, so hair does not carry a halo of the "
      "old background. Supports spatial Fields."};
  static_assert(tips.size() == core::kRefineMatteParameters.size());
  for (std::size_t i = 0; i < core::kRefineMatteParameters.size(); ++i) {
    const auto spec = core::kRefineMatteParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::RefineMatteSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Refine Matte ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setToolTip(tips[i]); bind(field, id);
    updates_.push_back([field, spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Refine Matte",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::RefineMattePatch patch; patch.*spec.patch = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum);
      core::EffectProperties properties; properties.refine_matte = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper); rows.push_back(wrapper);
  }
  pair_property_rows(layout_, rows[0], rows[1]);
  hide();
}
RefineMatteEffectControls::~RefineMatteEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool RefineMatteEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void RefineMatteEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::refine_matte;
  setVisible(active_); if (active_) refresh();
}
auto RefineMatteEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::refine_matte)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::refine_matte)
      result.push_back({t, found->refine_matte, found->refine_matte_keep, found->refine_matte_remove});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> RefineMatteEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void RefineMatteEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void RefineMatteEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Refine Matte", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void RefineMatteEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void RefineMatteEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void RefineMatteEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
