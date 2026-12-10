#include "cloner_controls.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/selection_object.hpp"
#include "attribute_help.hpp"
#include "inspector_axis_row.hpp"

namespace vecto::ui::windows {

ClonerControls::ClonerControls(core::EditorServices& editor, std::function<void()> changed,
               std::function<void()> preview, std::function<void(QString)> failed,
               QWidget* parent, bool points_only)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)), points_only_(points_only) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setSpacing(0);
  distribution_ = new QWidget(this);
  sources_ = new QWidget(this);
  transform_ = new QWidget(this);
  appearance_ = new QWidget(this);
  distribution_form_ = new QFormLayout(distribution_);
  sources_form_ = new QFormLayout(sources_);
  transform_form_ = new QFormLayout(transform_);
  appearance_form_ = new QFormLayout(appearance_);
  distribution_form_->setObjectName(QStringLiteral("ClonerDistributionForm"));
  sources_form_->setObjectName(QStringLiteral("ClonerSourcesForm"));
  transform_form_->setObjectName(QStringLiteral("ClonerTransformForm"));
  appearance_form_->setObjectName(QStringLiteral("ClonerDisplayForm"));
  for (auto* form : {distribution_form_, sources_form_, transform_form_,
                     appearance_form_}) {
    form->setContentsMargins(8, 8, 8, 12);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(6);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setFormAlignment(Qt::AlignTop);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setSizeConstraint(QLayout::SetMinAndMaxSize);
  }
  const auto page = [this](QWidget* content,const char* name) {
    auto* scroll=new QScrollArea(this);scroll->setObjectName(name);
    scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(content);scroll->hide();return scroll;
  };
  distribution_page_=page(distribution_,"ClonerDistributionScroll");
  sources_page_=page(sources_,"ClonerSourcesScroll");
  transform_page_=page(transform_,"ClonerChildTransformsScroll");
  display_page_=page(appearance_,"ClonerDisplayScroll");
  layout->addWidget(distribution_page_);distribution_page_->show();
}

QWidget* ClonerControls::sources_page() const {return sources_page_;}

QWidget* ClonerControls::child_transforms_page() const {return transform_page_;}

QWidget* ClonerControls::display_page() const {return display_page_;}

void ClonerControls::refresh() {
  if(numeric_edit_ && editor_.session.transaction_active())return;
  numeric_edit_.release();
  const std::array pages{distribution_page_, sources_page_, transform_page_, display_page_};
  static constexpr std::string_view prefixes[]{"cloner.", core::kNodeEnabled, core::kGenerateDrawOrder};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  std::erase_if(descriptors, [this](const auto& property) {
    return !show_property(property.id) || (points_only_ &&
        (property.id.starts_with("cloner.source.") || property.id.starts_with("cloner.appearance.")));
  });
  order_cloner_properties(descriptors);
  if (refresh_.update(editor_, std::move(descriptors), {}, true)) {
    refresh_source_count();
    for (auto* page : pages) InspectorRefresh::refresh_animation(page->widget());
    return;
  }
  std::array<std::pair<int, int>, 4> scroll_positions;
  for (std::size_t index = 0; index < pages.size(); ++index) {
    scroll_positions[index] = {pages[index]->horizontalScrollBar()->value(),
                               pages[index]->verticalScrollBar()->value()};
  }
  for (auto* form : {distribution_form_, sources_form_, transform_form_,
                     appearance_form_}) clear(*form);
  source_count_ = new QLabel(sources_);
  source_count_->setObjectName(QStringLiteral("clonerEffectiveSources"));
  bind_attribute_help(source_count_, QStringLiteral("selection.effective_sources"));
  sources_form_->addRow(source_count_);
  refresh_source_count();
  const auto& properties = refresh_.properties();
  std::unordered_set<std::string> consumed;
  std::unordered_map<QFormLayout*, QString> sections;
  for (const auto& descriptor : properties) {
    if (consumed.contains(descriptor.id)) continue;
    // Draw Order is a generator setting the Cloner shows beside its Appearance Scope.
    const bool draw_order = descriptor.id == core::kGenerateDrawOrder || descriptor.id == core::kGenerateDrawOrderSeed;
    QFormLayout* form = descriptor.id.starts_with("cloner.source.") ? sources_form_ :
        descriptor.id.starts_with("cloner.transform.") ? transform_form_ :
        descriptor.id.starts_with("cloner.appearance.") || draw_order ? appearance_form_ :
        descriptor.id.starts_with("cloner.") || descriptor.id == core::kNodeEnabled
            ? distribution_form_ : nullptr;
    if (!form) continue;
    // Shared node properties open the tab's first section.
    const auto placed = draw_order ? std::string_view{"Appearance"}
                                   : core::find_property_definition(descriptor.id)->section;
    const auto section = placed.empty() ? QStringLiteral("Distribution")
        : QString::fromUtf8(placed.data(), static_cast<qsizetype>(placed.size()));
    if (sections[form] != section) {
      form->addRow(new AttributeGroupTitle(section, form->parentWidget()));
      sections[form] = section;
    }
    if (descriptor.id == core::kClonerDistribution) add_distribution(descriptor);
    else if (descriptor.type == core::PropertyType::number) {
      if (const auto pair = numeric_pair(descriptor.id)) {
        const auto found = std::ranges::find(properties, pair->second_id,
            &core::PropertyDescriptor::id);
        const auto third = pair->third_id.empty() ? properties.end()
            : std::ranges::find(properties, pair->third_id, &core::PropertyDescriptor::id);
        if (found != properties.end()) {
          add_number_pair(*form, descriptor, *found, third != properties.end() ? &*third : nullptr, *pair);
          consumed.insert(found->id);
          if (third != properties.end()) consumed.insert(third->id);
        } else rows_.add_row(*form, descriptor);
      } else rows_.add_row(*form, descriptor);
    } else if (reference_property(descriptor.id)) add_reference(*form, descriptor);
    else {
      rows_.add_row(*form, descriptor);
      if (descriptor.id == core::kClonerRadialPattern) add_fibonacci_preset(*form);
    }
  }
  for (std::size_t index = 0; index < pages.size(); ++index) {
    auto* page = pages[index];
    // Retiring focused fields can scroll the page. Settle the rebuilt form's
    // range before restoring the viewport (setValue clamps when rows shrink).
    page->widget()->layout()->activate();
    page->horizontalScrollBar()->setValue(scroll_positions[index].first);
    page->verticalScrollBar()->setValue(scroll_positions[index].second);
  }
}

void ClonerControls::refresh_source_count() {
  if (!source_count_) return;
  const auto& doc = editor_.session.document();
  const auto owner = editor_.session.inspected_selection().primary;
  bool collection{};
  if (owner) if (const auto* children = doc.children_of(*owner))
    collection = std::ranges::any_of(*children, [&](const auto& id) { return core::selection_object(doc, id); });
  source_count_->setVisible(collection);
  if (collection) source_count_->setText(QStringLiteral("%1 effective source hierarchies")
      .arg(core::selection_generator_sources(doc, *owner).size()));
}

void ClonerControls::clear(QFormLayout& form) {
  while (auto* item = form.takeAt(0)) {
    if (auto* widget = item->widget()) {widget->hide();widget->deleteLater();}
    delete item;
  }
}

bool ClonerControls::show_property(std::string_view id) const {
  using namespace core;
  if(points_only_&&id==kClonerUseBaseline)return false;
  const auto relevant=[&](const PointGenerationIntent& p) {
    const bool bounded = p.cloner_area_shape != ClonerAreaShape::none;
    if (!point_generation_layout_property_visible(p, id)) return false;
    if(id==kClonerAreaReference)return p.cloner_area_shape==ClonerAreaShape::reference;
    if(id==kClonerAreaWidth||id==kClonerAreaHeight||id=="cloner.area.linked_radii")return bounded && p.cloner_area_shape!=ClonerAreaShape::reference;
    if(id==kClonerAreaInnerRadius)return p.cloner_area_shape==ClonerAreaShape::donut;
    if(id==kClonerAreaSpacingX||id==kClonerAreaSpacingY||id==kClonerAreaOddRowOffset||
       id==kClonerAreaEvenRowOffset||id==kClonerAreaPhaseX||id==kClonerAreaPhaseY)
      return bounded && p.cloner_area_placement==ClonerAreaPlacement::even;
    if(id==kClonerAreaSeed)return p.cloner_area_placement!=ClonerAreaPlacement::even;
    if(id==kClonerAreaAmount)return bounded && p.cloner_area_placement!=ClonerAreaPlacement::even;
    if(id==kClonerAreaCount)return bounded && p.cloner_area_placement!=ClonerAreaPlacement::even&&p.cloner_area_amount==ClonerAreaAmount::count;
    if(id==kClonerAreaDensity)return bounded && p.cloner_area_placement!=ClonerAreaPlacement::even&&p.cloner_area_amount==ClonerAreaAmount::density;
    if(id==kClonerPathCount)return p.cloner_path_method==ClonerPathMethod::count||p.cloner_path_method==ClonerPathMethod::even;
    if(id==kClonerPathStep)return p.cloner_path_method==ClonerPathMethod::step;
    return true;
  };
  for(const auto& owner:editor_.session.inspected_selection().ordered) {
    if(const auto* p=editor_.session.displayed_document().find_point_generator(owner);p&&relevant(*p))return true;
    if(const auto* p=editor_.session.displayed_document().find_generate_modifier(owner);p&&relevant(*p))return true;
  }
  return false;
}

auto ClonerControls::numeric_pair(std::string_view id) -> std::optional<NumericPair> {
  if (id == core::kClonerPathAlongOffset) return NumericPair{{}, core::kClonerPathVariation,
      QStringLiteral("Along Offset"), QStringLiteral("Variation")};
  if (id == core::kClonerPathSpeed) return NumericPair{{}, core::kClonerPathSpeedVariation,
      QStringLiteral("Speed"), QStringLiteral("Speed Variation")};
  if (id == core::kClonerPathStart) return NumericPair{{}, core::kClonerPathEnd,
      QStringLiteral("Start"), QStringLiteral("End")};
  // X | Y | Z rows; Z of Rotation is the in-plane angle. The Z axes act inside a 3D Layer.
  const auto axes = [](QString group, std::string_view y, std::string_view z) {
    return NumericPair{std::move(group), y, QStringLiteral("X"), QStringLiteral("Y"), z};
  };
  if (id == core::kClonerPositionX) return axes(QStringLiteral("Position"), core::kClonerPositionY, core::kClonerPositionZ);
  if (id == core::kClonerRotationX) return axes(QStringLiteral("Rotation"), core::kClonerRotationY, core::kClonerRotation);
  if (id == core::kClonerScaleX) return axes(QStringLiteral("Scale"), core::kClonerScaleY, core::kClonerScaleZ);
  if (id == core::kClonerRowsOddAlong) return NumericPair{QStringLiteral("Row Along Offset"), core::kClonerRowsEvenAlong, QStringLiteral("Odd"), QStringLiteral("Even")};
  if (id == core::kClonerRowsOddAcross) return NumericPair{QStringLiteral("Copy Across Offset"), core::kClonerRowsEvenAcross, QStringLiteral("Odd"), QStringLiteral("Even")};
  if (id == core::kClonerGridCountX) return axes(QStringLiteral("Count"), core::kClonerGridCountY, core::kClonerGridCountZ);
  if (id == core::kClonerGridSpacingX)
    return axes(QStringLiteral("Spacing"), core::kClonerGridSpacingY, core::kClonerGridSpacingZ);
  if (id == core::kClonerGridOddRowX) return NumericPair{
      QStringLiteral("Offset X"), core::kClonerGridEvenRowX,
      QStringLiteral("Odd"), QStringLiteral("Even")};
  if (id == core::kClonerGridOddColumnY) return NumericPair{
      QStringLiteral("Offset Y"), core::kClonerGridEvenColumnY,
      QStringLiteral("Odd"), QStringLiteral("Even")};
  if (id == core::kClonerGridXStepPositionX)
    return axes(QStringLiteral("X Step Position"), core::kClonerGridXStepPositionY, core::kClonerGridXStepPositionZ);
  if (id == core::kClonerGridXStepRotationX)
    return axes(QStringLiteral("X Step Rotation"), core::kClonerGridXStepRotationY, core::kClonerGridXStepRotation);
  if (id == core::kClonerGridXStepScaleX)
    return axes(QStringLiteral("X Step Scale"), core::kClonerGridXStepScaleY, core::kClonerGridXStepScaleZ);
  if (id == core::kClonerGridYStepPositionX)
    return axes(QStringLiteral("Y Step Position"), core::kClonerGridYStepPositionY, core::kClonerGridYStepPositionZ);
  if (id == core::kClonerGridYStepRotationX)
    return axes(QStringLiteral("Y Step Rotation"), core::kClonerGridYStepRotationY, core::kClonerGridYStepRotation);
  if (id == core::kClonerGridYStepScaleX)
    return axes(QStringLiteral("Y Step Scale"), core::kClonerGridYStepScaleY, core::kClonerGridYStepScaleZ);
  if (id == core::kClonerGridZStepPositionX)
    return axes(QStringLiteral("Z Step Position"), core::kClonerGridZStepPositionY, core::kClonerGridZStepPositionZ);
  if (id == core::kClonerGridZStepRotationX)
    return axes(QStringLiteral("Z Step Rotation"), core::kClonerGridZStepRotationY, core::kClonerGridZStepRotation);
  if (id == core::kClonerGridZStepScaleX)
    return axes(QStringLiteral("Z Step Scale"), core::kClonerGridZStepScaleY, core::kClonerGridZStepScaleZ);
  if (id == core::kClonerRadialRadius)
    return NumericPair{QStringLiteral("Radius"), core::kClonerRadialRadiusY};
  if (id == core::kClonerAreaSpacingX)
    return NumericPair{QStringLiteral("Spacing"), core::kClonerAreaSpacingY};
  if (id == core::kClonerAreaOddRowOffset)
    return NumericPair{QStringLiteral("Offset X"), core::kClonerAreaEvenRowOffset,
        QStringLiteral("Odd"), QStringLiteral("Even")};
  if (id == core::kClonerAreaPhaseX)
    return NumericPair{QStringLiteral("Phase"), core::kClonerAreaPhaseY};
  return std::nullopt;
}

void ClonerControls::add_number_pair(QFormLayout& form, const core::PropertyDescriptor& first,
                     const core::PropertyDescriptor& second, const core::PropertyDescriptor* third,
                     const NumericPair& pair) {
  auto* row = new QWidget(form.parentWidget());
  // Each axis owns its key followed by its complete label. An external form
  // label would put "Position"/"Radius" before the first key marker.
  auto* first_field = rows_.number(first, row,
      pair.group.isEmpty() ? pair.first_label : pair.group + QLatin1Char(' ') + pair.first_label);
  auto* second_field = rows_.number(second, row, pair.second_label);
  if (third) fill_axis_row(*row, {first_field, second_field, rows_.number(*third, row, pair.third_label)});
  else fill_axis_row(*row, {first_field, second_field});
  form.addRow(row);
}

void ClonerControls::add_reference(QFormLayout& form, const core::PropertyDescriptor& descriptor) {
  auto* field = rows_.reference(descriptor, form.parentWidget());
  form.addRow(rows_.label(QString::fromStdString(descriptor.label), field, descriptor), field);
}

void ClonerControls::add_fibonacci_preset(QFormLayout& form) {
  auto* preset = new QPushButton(QStringLiteral("Fibonacci / Sunflower"), form.parentWidget());
  preset->setObjectName(QStringLiteral("ClonerFibonacciPreset"));
  connect(preset, &QPushButton::clicked, this, [this] {
    const auto result = editor_.properties.set_properties({{std::string(core::kClonerRadialPattern), std::string("1")},
        {std::string(core::kClonerSpiralAngle), 137.50776405003785},
        {std::string(core::kClonerSpiralEqualArea), true}}, "Fibonacci / Sunflower Preset");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
  });
  form.addRow(QStringLiteral("Preset"), preset);
}

bool ClonerControls::reference_property(std::string_view id) {
  return id == core::kClonerAreaReference || id == core::kClonerPathReference ||
      id == core::kClonerPointCloudReference;
}

void ClonerControls::add_distribution(const core::PropertyDescriptor& descriptor) {
  auto* field = rows_.choice(descriptor, distribution_, {}, "Change Cloner Distribution");
  field->setObjectName(QStringLiteral("ClonerDistribution"));
  field->setAccessibleName(QStringLiteral("Cloner distribution mode"));
  distribution_form_->addRow(rows_.label(QStringLiteral("Mode"), field, descriptor), field);
}

}  // namespace vecto::ui::windows
