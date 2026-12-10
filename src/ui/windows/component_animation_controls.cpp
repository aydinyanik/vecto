#include "component_animation_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/length_properties.hpp"
#include "attribute_help.hpp"

namespace vecto::ui::windows {

AuthoredControlBinding affine_control_binding(
    std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)> addresses,
    std::string prefix,bool animatable) {
  return {.animatable=animatable,.addresses=[addresses=std::move(addresses),prefix=std::move(prefix)] {
    std::vector<core::AnimationPropertyAddress> result;
    for(const auto* field:{"a","b","c","d","tx","ty"}) {
      const auto targets=addresses(prefix+field);
      result.insert(result.end(),targets.begin(),targets.end());
    }
    return result;
  },.compound=true};
}

AnimationKeyButton* bind_authored_key(core::EditorServices& editor,
    const AuthoredControlBinding& binding,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* field,QWidget* parent) {
  bind_attribute_help(field,QString::fromStdString(binding.property),
      binding.addresses ? std::function<QStringList()>([addresses=binding.addresses] {
        QStringList result;
        for(const auto& address:addresses()) result.push_back(QString::fromStdString(address.property));
        return result;
      }) : std::function<QStringList()>{},binding.label);
  if(field) field->setProperty("animatable",binding.animatable);
  if(auto* numeric=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field)) {
    numeric->setProperty("lengthProperty",core::property_is_length(binding.property) &&
        !core::property_is_simulation_length(binding.property));
    if(const auto* board=editor.session.document().find_artboard(editor.session.active_artboard_id());
       board && core::property_is_length(binding.property)) numeric->setLengthUnit(board->settings.unit);
  }
  if(!binding.animatable) return nullptr;
  QString name=binding.label;
  if(name.isEmpty() && !binding.property.empty()) name=QString::fromStdString(binding.property);
  if(name.isEmpty() && field) name=field->accessibleName();
  if(name.isEmpty()) if(auto* button=qobject_cast<QAbstractButton*>(field)) name=button->text();
  auto* key=new AnimationKeyButton(editor,binding.property.empty() ? name.toStdString() : binding.property,
      std::move(changed),std::move(failed),dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field),parent);
  key->setAccessibleName(QStringLiteral("Keyframe %1").arg(name));
  key->setProperty("animationCompound",binding.compound);
  if(binding.addresses) key->setAddressProvider(binding.addresses);
  key->bindField(field);
  return key;
}

AnimationKeyButton* authored_property_key(core::EditorServices& editor,std::string property,
    std::function<void()> changed,std::function<void(QString)> failed,
    QWidget* field,QWidget* parent,bool animatable) {
  return bind_authored_key(editor,{.animatable=animatable,.property=std::move(property)},
      std::move(changed),std::move(failed),field,parent);
}

AnimationKeyButton* component_key(core::EditorServices& editor, QString label,
    AnimationKeyButton::AddressProvider addresses, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent,
    QWidget* field) {
  return bind_authored_key(editor,{.animatable=true,.label=std::move(label),.addresses=std::move(addresses)},
      std::move(changed),std::move(failed),field,parent);
}

QWidget* authored_property_label(core::EditorServices& editor,std::string property,
    QString text,QWidget* field,QWidget* parent,bool animatable,
    std::function<void()> changed,std::function<void(QString)> failed) {
  auto* row=new QWidget(parent);
  auto* layout=new QHBoxLayout(row);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(3);
  if(auto* key=bind_authored_key(editor,{.animatable=animatable,.property=std::move(property)},
      std::move(changed),std::move(failed),field,row)) key->hide();
  auto* label=new QLabel(std::move(text),row); label->setBuddy(field);
  layout->addWidget(label,0,Qt::AlignVCenter);
  return row;
}

void show_component_numeric_mixed(ui::ScrubbableDoubleSpinBox& field,
    const core::Document& sampled,const std::vector<core::AnimationPropertyAddress>& addresses,double scale) {
  std::optional<double> first;
  bool mixed{};
  for (const auto& address : addresses) {
    const auto value=core::animation_base_value(sampled,address.owner,address.property);
    if (!value || (!std::holds_alternative<double>(*value) && !std::holds_alternative<std::int64_t>(*value))) continue;
    const auto number=(std::holds_alternative<double>(*value)
        ? std::get<double>(*value) : static_cast<double>(std::get<std::int64_t>(*value)))*scale;
    if (first && *first!=number) mixed=true;
    if (!first) first=number;
  }
  if (first) set_numeric_mixed(field,mixed,*first);
}

ComponentKeyRow::ComponentKeyRow(QWidget* field, AnimationKeyButton* key, QWidget* parent,QWidget* visibility_source)
  : QWidget(parent), field_(visibility_source ? visibility_source : field) {
  setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  auto* row=new QHBoxLayout(this); row->setContentsMargins(0,0,0,0); row->setSpacing(5);
  if(!key->boundField()) key->bindField(visibility_source ? visibility_source : field);
  row->addWidget(field,1);
  field_->installEventFilter(this);
}

bool ComponentKeyRow::eventFilter(QObject* watched,QEvent* event) {
  if (watched==field_ && (event->type()==QEvent::ShowToParent || event->type()==QEvent::HideToParent))
    setVisible(!field_->isHidden());
  return QWidget::eventFilter(watched,event);
}

AnimationKeyButton* AuthoredControlBindings::leading(core::EditorServices& editor,QWidget* field,
    const AuthoredControlBinding& binding,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent) {
  auto* key=bind_authored_key(editor,binding,std::move(changed),std::move(failed),field,parent);
  std::erase_if(keys_,[](const auto& existing){return existing.isNull();});
  if(key) keys_.push_back(key);
  return key;
}

QWidget* AuthoredControlBindings::label(core::EditorServices& editor,QWidget* field,QString caption,const AuthoredControlBinding& binding,
    std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent) {
  auto* row=new QWidget(parent);
  auto* layout=new QHBoxLayout(row); layout->setContentsMargins(0,0,0,0); layout->setSpacing(3);
  (void)leading(editor,field,binding,std::move(changed),std::move(failed),row);
  auto* text=new QLabel(std::move(caption),row); text->setBuddy(field);
  layout->addWidget(text); return row;
}

auto AuthoredControlBindings::row(core::EditorServices& editor,QWidget* field,const AuthoredControlBinding& binding,
    std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent) -> Row {
  auto* key=leading(editor,field,binding,std::move(changed),std::move(failed),parent);
  QWidget* contents=field;
  if(!binding.label.isEmpty()) {
    contents=new QWidget(parent);
    auto* layout=new QHBoxLayout(contents); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    auto* caption=new QLabel(binding.label,contents); caption->setBuddy(field);
    layout->addWidget(caption); layout->addWidget(field,1);
  }
  return {key ? new ComponentKeyRow(contents,key,parent,field) : contents,key};
}

std::pair<int,QString> AuthoredControlBindings::takeFormRow(QFormLayout& form,QWidget* field) {
  int index{}; QFormLayout::ItemRole role{}; form.getWidgetPosition(field,&index,&role);
  QString caption; if(auto* label=qobject_cast<QLabel*>(form.labelForField(field))) caption=label->text();
  const auto taken=form.takeRow(index);
  if(taken.labelItem) {delete taken.labelItem->widget(); delete taken.labelItem;}
  delete taken.fieldItem;
  return {index,caption};
}

auto AuthoredControlBindings::formRow(core::EditorServices& editor,QFormLayout& form,QWidget* field,AuthoredControlBinding binding,
    std::function<void()> changed,std::function<void(QString)> failed) -> Row {
  const auto [index,caption]=takeFormRow(form,field);
  if(auto* numeric=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field)) numeric->setFieldLabel(caption);
  else binding.label=caption;
  const auto bound=row(editor,field,binding,std::move(changed),std::move(failed),form.parentWidget());
  form.insertRow(index,bound.widget); return bound;
}

void AuthoredControlBindings::refresh() {
  for(const auto& key:keys_) if(key) key->refresh();
}

}  // namespace vecto::ui::windows
