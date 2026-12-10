#include "inspector_refresh.hpp"
#include "ocio_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "vecto/color/ocio_transform.hpp"
#include "../../renderer/skia_ocio_effect.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include "file_browser_dialog.hpp"

namespace vecto::ui::windows {
void OcioEffectControls::group(const char* title, std::initializer_list<core::EffectType> types) {
  section_ = new QWidget(this); section_layout_ = new QVBoxLayout(section_);
  section_layout_->setContentsMargins(0,0,0,0); section_layout_->setSpacing(5);
  section_layout_->addWidget(new AttributeGroupTitle(title, section_));
  sections_.push_back({section_, types}); layout_->addWidget(section_);
}
void OcioEffectControls::build() {
  using T=core::EffectType;
  group("Configuration", {T::ocio_color_space,T::ocio_file,T::ocio_look,T::ocio_display,T::ocio_cdl});
  section_layout_->addWidget(text("Config", "config", &S::config, &P::config, true));
  section_layout_->addWidget(toggle("Inverse", "inverse", &S::inverse, &P::inverse));
  group("Color Spaces", {T::ocio_color_space,T::ocio_look});
  section_layout_->addWidget(text("Input", "source", &S::source, &P::source));
  section_layout_->addWidget(text("Output", "destination", &S::destination, &P::destination));
  group("LUT", {T::ocio_file});
  section_layout_->addWidget(text("File", "file", &S::file, &P::file, true));
  section_layout_->addWidget(toggle("Tetrahedral interpolation", "tetrahedral", &S::tetrahedral, &P::tetrahedral));
  group("Look", {T::ocio_look});
  section_layout_->addWidget(text("Look", "look", &S::look, &P::look));
  section_layout_->addWidget(text("Named", "named_transform", &S::named_transform, &P::named_transform));
  group("Display / View", {T::ocio_display});
  section_layout_->addWidget(text("Input", "source", &S::source, &P::source));
  section_layout_->addWidget(text("Display", "display", &S::display, &P::display));
  section_layout_->addWidget(text("View", "view", &S::view, &P::view));
  const auto rgb=[this](const char* label, const char* r, const char* g, const char* b,
      double S::*rm, double S::*gm, double S::*bm,
      std::optional<double> P::*rp, std::optional<double> P::*gp, std::optional<double> P::*bp, double low) {
    group(label,{core::EffectType::ocio_cdl});
    auto* row=new QWidget(section_); auto* layout=new QHBoxLayout(row);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    layout->addWidget(number("R",r,rm,rp,low),1);
    layout->addWidget(number("G",g,gm,gp,low),1);
    layout->addWidget(number("B",b,bm,bp,low),1);
    section_layout_->addWidget(row);
  };
  rgb("Slope","slope_red","slope_green","slope_blue",&S::slope_red,&S::slope_green,&S::slope_blue,
      &P::slope_red,&P::slope_green,&P::slope_blue,0);
  rgb("Offset","offset_red","offset_green","offset_blue",&S::offset_red,&S::offset_green,&S::offset_blue,
      &P::offset_red,&P::offset_green,&P::offset_blue,-100);
  rgb("Power","power_red","power_green","power_blue",&S::power_red,&S::power_green,&S::power_blue,
      &P::power_red,&P::power_green,&P::power_blue,.001);
  group("CDL",{T::ocio_cdl});
  section_layout_->addWidget(number("Saturation","saturation",&S::saturation,&P::saturation));
  section_layout_->addWidget(toggle("Preserve extended range", "cdl_no_clamp", &S::cdl_no_clamp, &P::cdl_no_clamp));
  auto* exchange=new QWidget(section_);auto* exchange_layout=new QHBoxLayout(exchange);
  exchange_layout->setContentsMargins(0,0,0,0);exchange_layout->setSpacing(5);
  auto* import=new QPushButton("Import CDL",exchange);auto* export_button=new QPushButton("Export CDL",exchange);
  bind_attribute_help(import,"OcioImportCdl");bind_attribute_help(export_button,"OcioExportCdl");
  exchange_layout->addWidget(import);exchange_layout->addWidget(export_button);section_layout_->addWidget(exchange);
  connect(import,&QPushButton::clicked,this,[this] {
    const auto path=run_file_browser(this,{.title="Import ASC CDL",.filters="ASC Color Correction (*.cc)"});
    if(path.isEmpty())return;
    try {apply(properties(color::read_cdl(path.toStdString())));}
    catch(const std::exception& e){failed_(QString::fromUtf8(e.what()));}
  });
  connect(export_button,&QPushButton::clicked,this,[this] {
    if(gesture_)gesture_.commit();const auto entries=targets();if(entries.empty())return;
    if(std::ranges::any_of(entries,[&](const auto& e){return e.settings!=entries.front().settings;})) {
      failed_("Select one CDL grade or matching grades to export");return;
    }
    const auto path=run_file_browser(this,{.mode=FileBrowserMode::save,.title="Export ASC CDL",
        .filters="ASC Color Correction (*.cc)",.suggested_name="Grade.cc"});
    if(path.isEmpty())return;
    try {color::write_cdl(path.toStdString(),entries.front().settings);}
    catch(const std::exception& e){failed_(QString::fromUtf8(e.what()));}
  });
  status_=new QLabel(this); status_->setWordWrap(true); layout_->addWidget(status_);
}
QWidget* OcioEffectControls::text(const char* label, const char* name, std::string S::*member,
    std::optional<std::string> P::*edit, bool file) {
  auto* row=new QWidget(this); auto* layout=new QHBoxLayout(row);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  auto* caption=new QLabel(label,row); layout->addWidget(caption);
  const auto submit=[this,edit](const std::string& value) { P patch; patch.*edit=value; apply(properties(patch)); };
  if (file) {
    auto* input=new QLineEdit(row); input->setAccessibleName(QStringLiteral("OCIO ")+label);
    caption->setBuddy(input); bind(input,name,false); layout->addWidget(input,1);
    bind_property_default(input,S{}.*member,submit);
    connect(input,&QLineEdit::editingFinished,this,[this,input,submit] {
      if (!refreshing_ && input->isModified()) { input->setModified(false); submit(input->text().toStdString()); }
    });
    updates_.push_back([this,input,member,name](const Entries& entries) {
      if (InspectorRefresh::preserve_pending_input(input, editor_)) return;
      const auto& value=entries.front().settings.*member;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t){return t.settings.*member!=value;});
      const QSignalBlocker block(input); input->setText(mixed ? QString{} : QString::fromStdString(value));
      input->setPlaceholderText(mixed ? QString(QChar(0x2014)) : (std::string_view(name)=="config"?QStringLiteral("Bundled configuration"):QStringLiteral("Choose LUT file")));
    });
    auto* browse=new QPushButton("Browse",row); browse->setAccessibleName(QStringLiteral("Browse OCIO ")+label); layout->addWidget(browse);
    bind_attribute_help(browse,QString::fromStdString("effect.item.ocio."+std::string(name)));
    connect(browse,&QPushButton::clicked,this,[this,submit,name] {
      const auto path=run_file_browser(this,{.title=QStringLiteral("Select OCIO resource"),
          .filters=std::string_view(name)=="config" ? QStringLiteral("OCIO configuration (*.ocio)") : QStringLiteral("Color transforms (*)")});
      if (!path.isEmpty()) submit(path.toStdString());
    });
  } else {
    auto* input=new QComboBox(row); input->setAccessibleName(QStringLiteral("OCIO ")+label);
    input->setPlaceholderText(QString(QChar(0x2014))); caption->setBuddy(input); bind(input,name,false);
    layout->addWidget(input,1); bind_property_default(input,S{}.*member,submit);
    connect(input,qOverload<int>(&QComboBox::activated),this,[this,input,submit](int i) {
      if (!refreshing_ && i>=0) submit(input->itemData(i).toString().toStdString());
    });
    updates_.push_back([input,member,name,cached=std::optional<color::OcioConfigInfo>{},key=std::string{}](const Entries& entries) mutable {
      const QSignalBlocker block(input); const auto& first=entries.front().settings;
      QStringList choices;
      try {
        if (!cached || key!=first.config) {cached=color::ocio_config_info(first.config);key=first.config;}
        const auto& info=*cached;
        const std::string_view key(name);
        const auto* values=&info.spaces;
        if (key=="look") values=&info.looks;
        if (key=="named_transform") values=&info.named;
        for (const auto& value:*values) choices.push_back(QString::fromStdString(value));
        if (key=="display" || key=="view") {
          choices.clear();
          for (const auto& [display,views]:info.displays) {
            if (key=="display") choices.push_back(QString::fromStdString(display));
            else if (display==first.display) for (const auto& view:views) choices.push_back(QString::fromStdString(view));
          }
        }
        if (key=="look" || key=="named_transform") choices.prepend(QString{});
      } catch (const std::exception&) { /* Status below reports the resource error. */ }
      const auto current=QString::fromStdString(first.*member);
      if (!choices.contains(current)) choices.push_back(current);
      QStringList existing; for (int i=0;i<input->count();++i) existing.push_back(input->itemData(i).toString());
      if (existing!=choices) { input->clear(); for (const auto& value:choices) input->addItem(value.isEmpty()?QStringLiteral("None"):value,value); }
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t){return t.settings.*member!=first.*member;});
      input->setProperty("vectoMixed",mixed); input->setCurrentIndex(mixed?-1:input->findData(current));
    });
  }
  return row;
}
QWidget* OcioEffectControls::toggle(const char* label, const char* name, bool S::*member, std::optional<bool> P::*edit) {
  auto* input=new MixedStateCheckBox(label,this,S{}.*member); input->setAccessibleName(label); bind(input,name);
  updates_.push_back([input,member](const Entries& entries) {
    const bool value=entries.front().settings.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t){return t.settings.*member!=value;});
    const QSignalBlocker block(input); input->setCheckState(mixed?Qt::PartiallyChecked:value?Qt::Checked:Qt::Unchecked);
  });
  connect(input,&QCheckBox::toggled,this,[this,edit](bool value){if (!refreshing_) {P p;p.*edit=value;apply(properties(p));}});
  return input;
}
void OcioEffectControls::update_status() {
  const auto entries=targets(); if (entries.empty()) return;
  const auto key=std::pair{type_,entries.front().settings};
  if (checked_ == key) return;
  checked_=key;
  try {
    const color::OcioTransform processor(type_,entries.front().settings);
    const renderer::SkiaOcioEffect validated(processor.shader());
    status_->clear(); status_->hide();
  }
  catch (const std::exception& e) { status_->setText(QString::fromUtf8(e.what())); status_->show(); }
}
OcioEffectControls::OcioEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("OcioEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  build();
  hide();
}

OcioEffectControls::~OcioEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool OcioEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void OcioEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && core::is_ocio_effect(effect->type);
  if (effect) type_ = effect->type;
  setVisible(active_); if (active_) refresh();
}
auto OcioEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(type_)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && core::is_ocio_effect(found->type)) result.push_back({t, found->ocio});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> OcioEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void OcioEffectControls::bind(QWidget* field, const char* name, bool animated) {
  const auto id = std::string("ocio.") + name; field->setObjectName(QString::fromStdString(id));
  bind_attribute_help(field, QString::fromStdString("effect.item."+id));
  bindings_.leading(editor_, field, {.animatable = animated, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties OcioEffectControls::properties(const P& patch) {
  core::EffectProperties p; p.ocio = patch; return p;
}
QWidget* OcioEffectControls::number(const char* label, const char* name, double S::* member,
    std::optional<double> P::* edit, double low) {
  auto* wrapper = ui::make_numeric_field(label, (S{}.*member),
      {.accessible_name = QStringLiteral("OCIO CDL ") + QString::fromUtf8(name).replace('_', ' '), .minimum = low, .maximum = 100,
       .decimals = 4, .step = .01, .scrub = .01}, this);
  auto* field = wrapper->editor(); bind(field, name);
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return;
    P patch; patch.*edit = value; stream(properties(patch));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
bool OcioEffectControls::begin() {
  return gesture_.begin_effects("Edit OCIO Transform", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool OcioEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void OcioEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}
void OcioEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void OcioEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget, types] : sections_)
    widget->setVisible(std::ranges::find(types, type_) != types.end());
  update_status();
  bindings_.refresh();
}
void OcioEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
