#include "brush_settings.hpp"
#include "attribute_help.hpp"
#include "brush_setting_availability.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

const core::AppearanceEntry* selected_brush_entry(const core::Document& document,
    const core::AppearanceEntrySelection& target) {
  if (const auto* entries = document.appearance.appearance_entries(target.target))
    for (const auto& entry : *entries)
      if (entry.id == target.entry && entry.kind == core::AppearanceEntryKind::stroke) return &entry;
  return nullptr;
}

BrushSettings::BrushSettings(core::EditorServices& editor, Callbacks callbacks, QWidget* parent)
  : QDialog(parent,Qt::Tool|Qt::FramelessWindowHint), editor_(editor), callbacks_(std::move(callbacks)) { createUi();setSizeGripEnabled(true); }

void BrushSettings::openPreset(const core::BrushPreset& preset) {
  buildPages();finish();sessions_.clear();drawing_before_=editor_.pencil.drawing_brush();pending_={};color_edits_.clear(); pending_changes_=false; draft_=factory_=preset.stroke;
  name_->setText(QString::fromStdString(preset.name)); selected_texture_=0;
  if(auto* expand=findChild<QToolButton*>(QStringLiteral("BrushExpand_stroke_width")))
    expand->setChecked(preset.stroke.brush_behavior.get().mappings[0].control!=core::BrushControl::none);
  refresh(); show(); refresh(); raise(); activateWindow();
}

void BrushSettings::refresh() {
  if(loading_) return;
  buildPages();
  loading_=true;
  captureSession();
  if(!pending_changes_) {
    const auto selected=targets();
    if(!selected.empty()) if(const auto* entry=selected_brush_entry(editor_.session.displayed_document(),selected.front())) draft_=*entry;
  }
  if(!color_edits_.empty())updateStagedColor();
  refreshTextures();
  releaseGates();
  for(const auto& update : updates_) update();
  for(const auto& update : texture_updates_) update();
  applyGates();
  preview_->setBrush(draft_);
  fitting_preview_->setBrush(draft_);
  if (original_preview_) {
    auto original=draft_; original.brush_colorization=core::BrushColorization::original;
    original.brush_hue=0; original.brush_saturation=original.brush_brightness=1;
    // The color channels: Hue, Saturation, Brightness and Opacity.
    for(std::size_t i=core::kBrushHueChannel;i<=core::kBrushOpacityChannel;++i)
      original.brush_behavior.write().mappings[i].control=core::BrushControl::none;
    original.brush_secondary_mix=0; original.brush_behavior.write().mappings[core::kBrushSecondaryMixChannel]={};
    original_preview_->setBrush(original); color_preview_->setBrush(draft_);
  }
  if (color_) { color_->setColor(draft_.color); color_->setMixedColor(colorMixed()); }
  if (secondary_color_) {
    std::optional<core::Color> first; bool mixed_secondary{};
    if(!pending_changes_) for(const auto& target:targets()) if(const auto* entry=selected_brush_entry(editor_.session.displayed_document(),target)) {
      mixed_secondary|=first && *first!=entry->brush_secondary_color; first=entry->brush_secondary_color;
    }
    // Targets keep their own secondary color (presets never replace it) until edited here.
    secondary_color_->setColor(pending_.brush_secondary_color || !first ? draft_.brush_secondary_color : *first);
    secondary_color_->setMixedColor(mixed_secondary);
  }
  { const QSignalBlocker block(smoothing_); smoothing_->setValue(callbacks_.smoothing ? callbacks_.smoothing()*100 : 25); }
  bindings_.refresh(); loading_=false;
}

void BrushSettings::closeEvent(QCloseEvent* event) {
  // A hidden editor was already resolved (Keep, Save or Discard); quitting the app must not ask again.
  if(isVisible() && !confirmClose()){event->ignore();return;}
  closing_=true;QDialog::closeEvent(event);closing_=false;
}

void BrushSettings::reject() {
  if(gesture_) { cancel(); return; }
  if(closing_ || confirmClose())QDialog::reject();
}

// Return confirms the focused field; it never clicks whichever button Qt made the default.
void BrushSettings::keyPressEvent(QKeyEvent* event) {
  if(event->key()==Qt::Key_Return || event->key()==Qt::Key_Enter) {event->accept();return;}
  QDialog::keyPressEvent(event);
}

bool BrushSettings::eventFilter(QObject* object,QEvent* event) {
  if(object==close_button_ && (event->type()==QEvent::Enter || event->type()==QEvent::Leave))
    close_button_->setIcon(ui_icon(u"x",{20,20},event->type()==QEvent::Enter ? QByteArrayLiteral("#FFFFFF"):QByteArrayLiteral("#999C92")));
  if(object==titlebar_) {
    if(event->type()==QEvent::MouseButtonPress) {
      auto* mouse=static_cast<QMouseEvent*>(event);
      if(mouse->button()==Qt::LeftButton) {
        title_drag_.reset();
        // Match the main header: compositor-owned moves on Wayland, logical
        // screen-pixel offsets for a normal frameless window elsewhere.
        if(QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
          if(windowHandle())windowHandle()->startSystemMove();return true;
        }
        title_drag_=mouse->globalPosition().toPoint()-frameGeometry().topLeft();titlebar_->grabMouse();return true;
      }
    } else if(event->type()==QEvent::MouseMove && title_drag_) {
      const auto* mouse=static_cast<QMouseEvent*>(event);
      if(mouse->buttons().testFlag(Qt::LeftButton))move(mouse->globalPosition().toPoint()-*title_drag_);
      else {title_drag_.reset();if(mouseGrabber()==titlebar_)titlebar_->releaseMouse();}return true;
    } else if(event->type()==QEvent::MouseButtonRelease || event->type()==QEvent::UngrabMouse || event->type()==QEvent::Hide) {
      title_drag_.reset();if(mouseGrabber()==titlebar_)titlebar_->releaseMouse();
    }
  }
  if(event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape)
    if(auto* slider=qobject_cast<QSlider*>(object);slider && gesture_) {
      cancel();slider->setSliderDown(false);return true;
    }
  return QDialog::eventFilter(object,event);
}

std::vector<core::AppearanceEntrySelection> BrushSettings::targets() const {
  return gesture_ ? gesture_targets_ : (callbacks_.targets ? callbacks_.targets() : editor_.pencil.brush_targets());
}

std::string BrushSettings::resolvedField(const core::AppearanceEntry& entry, const std::string& field) const {
  auto index=selected_texture_;auto suffix=field;
  if(field.starts_with("texture@")) {
    const auto dot=field.find('.');if(dot==std::string::npos)return {};
    index=std::size_t(field[8]-'0');suffix="texture."+field.substr(dot+1);
  }
  if(suffix.starts_with("texture.")) {
    if(index>=draft_.brush_behavior.get().textures.size())return {};
    suffix="brush.texture."+draft_.brush_behavior.get().textures[index].id.text()+'.'+suffix.substr(8);
  }
  return targetBrushField(entry,suffix);
}

std::string BrushSettings::targetBrushField(const core::AppearanceEntry& entry,const std::string& field) const {
  auto result=field;
  if(field.starts_with("brush.texture.")) {
    const auto dot=field.find('.',14);if(dot==std::string::npos)return {};
    const auto& layers=draft_.brush_behavior.get().textures;
    const auto layer=std::ranges::find_if(layers,[&](const auto& item){return item.id.text()==field.substr(14,dot-14);});
    if(layer==layers.end() || std::size_t(layer-layers.begin())>=entry.brush_behavior.get().textures.size())return {};
    result="brush.texture."+entry.brush_behavior.get().textures[layer-layers.begin()].id.text()+'.'+field.substr(dot+1);
  }
  const auto curve=field.find("curve.point.");if(curve==std::string::npos)return result;
  const auto* original=core::brush_mapping(draft_.brush_behavior.get(),field.substr(0,curve));
  const auto at=result.find("curve.point.");const auto* target=core::brush_mapping(entry.brush_behavior.get(),result.substr(0,at));
  const auto dot=field.find('.',curve+12);if(!original || !target || dot==std::string::npos)return {};
  const auto id=core::Uuid{field.substr(curve+12,dot-curve-12)};
  if(std::ranges::find(target->curve,id,&core::SplineProfilePoint::id)!=target->curve.end())return result;
  const auto point=std::ranges::find(original->curve,id,&core::SplineProfilePoint::id);
  if(point==original->curve.end())return {};
  const auto mapped=core::corresponding_profile_index(std::size_t(point-original->curve.begin()),original->curve.size(),target->curve.size());
  if(!mapped)return {};
  return result.substr(0,at+12)+target->curve[*mapped].id.text()+field.substr(dot);
}

auto BrushSettings::fieldValue(const core::AppearanceEntry& entry, const std::string& field) const -> std::optional<Value> {
  if (field=="opacity") return entry.opacity;
  if (field=="stroke_width") return entry.stroke_width;
#define BRUSH_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(field==#MEMBER)return core::brush_component_value(entry.MEMBER);
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  std::optional<Value> result;
  core::visit_brush_component(entry.brush_behavior.get(),resolvedField(entry,field),[&](const auto& value,double,double) {
    result=core::brush_component_value(value); return true;
  });
  return result;
}

bool BrushSettings::mixed(const std::string& field) const {
  if(pending_changes_) return false;
  std::optional<Value> first;
  for(const auto& target:targets()) if(const auto* entry=selected_brush_entry(editor_.session.displayed_document(),target)) {
    const auto value=fieldValue(*entry,field); if(!value)continue;
    if(first && *first!=*value)return true;
    first=value;
  }
  return false;
}

std::vector<core::AnimationPropertyAddress> BrushSettings::addresses(const std::string& field) const {
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& target:targets()) {
    const auto* entry=selected_brush_entry(editor_.session.displayed_document(),target);
    if(!entry)continue;
    const auto resolved=resolvedField(*entry,field); if(resolved.empty())return {};
    result.push_back({target.target.id,field=="opacity" ? core::appearance_compositing_property(target.entry,field) :
        field=="color" ? "appearance.entry."+target.entry.text()+".color" : core::stroke_animation_property(target.entry,resolved)});
  }
  return result;
}

void BrushSettings::bind(QWidget* widget,const std::string& field,QString label) {
  // Wet media settings are raster tool data, never animated.
  auto* key=bindings_.leading(editor_,widget,{.animatable=core::brush_component_animatable(field),.label=std::move(label),.addresses=[this,field]{return addresses(field);}},
      [this]{refresh(); notify();},callbacks_.failed,widget);
  if(key)key->hide();
  // A library preset has no stroke address to look help up by: name the setting's
  // help directly, so its description shows without a selected stroke.
  if(field.find('.')==std::string::npos)
    bind_attribute_help(widget,QStringLiteral("appearance.entry.item.stroke.")+QString::fromStdString(field));
  gate(widget,field);
}

void BrushSettings::gate(QWidget* widget,const std::string& field,std::string amount_mapping) {
  const auto found=std::ranges::find(gates_,widget,[](const Gate& entry){return entry.widget.data();});
  if(found==gates_.end()) {
    gates_.push_back({widget,field,std::move(amount_mapping)});
    return;
  }
  found->field=field;
  found->amount_mapping=std::move(amount_mapping);
}

// Runs before the controls update, so their own enabled state decides again.
void BrushSettings::releaseGates() {
  std::erase_if(gates_,[](const Gate& entry){return !entry.widget;});
  for(auto& entry:gates_) {
    entry.widget->setProperty(attribute_help_override_key,QString{});
    if(!entry.disabled)continue;
    entry.widget->setEnabled(true);
    entry.disabled=false;
  }
}

void BrushSettings::applyGates() {
  // Brushes of different types disagree on what applies; leave everything editable.
  if(mixed("brush_family"))return;
  for(auto& entry:gates_) {
    if(!entry.widget)continue;
    bool driven=false;
    if(!entry.amount_mapping.empty()) {
      const auto* mapping=mappingValue(draft_,entry.amount_mapping);
      driven=mapping && mapping->control!=core::BrushControl::none;
    }
    const auto help=brush_setting_unavailable_help(draft_,entry.field,driven);
    if(help.isEmpty())continue;
    entry.widget->setProperty(attribute_help_override_key,help);
    if(!entry.widget->isEnabled())continue;
    entry.widget->setEnabled(false);
    entry.disabled=true;
  }
}

void BrushSettings::setValue(const std::string& field, Value value, bool continuous) {
  core::AppearanceProperties patch;
  if(field=="opacity") patch.opacity=std::get<double>(value);
  else if(field=="stroke_width") patch.stroke_width=std::get<double>(value);
#define BRUSH_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) \
  else if(field==#MEMBER) { auto member=core::AppearanceEntry{}.MEMBER; if(!core::assign_brush_component(member,value,LOW,HIGH))return; patch.MEMBER=member; }
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  else { const auto resolved=resolvedField(draft_,field); if(resolved.empty())return; patch.brush_edits.push_back({resolved,std::move(value)}); }
  change(patch,continuous);
}

void BrushSettings::merge(const core::AppearanceProperties& patch) {
  if(patch.stroke_width) {draft_.stroke_width=*patch.stroke_width; pending_.stroke_width=patch.stroke_width;}
  if(patch.opacity) {draft_.opacity=*patch.opacity; pending_.opacity=patch.opacity;}
  if(patch.color) {
    if(live_->isChecked()) {draft_.color=*patch.color;pending_.color=patch.color;}
    else appendColorEdit(*patch.color);
  }
#define BRUSH_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(patch.MEMBER) {draft_.MEMBER=*patch.MEMBER; pending_.MEMBER=patch.MEMBER;}
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  if(patch.brush_secondary_color) {draft_.brush_secondary_color=*patch.brush_secondary_color; pending_.brush_secondary_color=patch.brush_secondary_color;}
  if(patch.brush_art) {draft_.brush_art=*patch.brush_art; pending_.brush_art=patch.brush_art;}
  if(patch.brush_behavior) {draft_.brush_behavior=*patch.brush_behavior; pending_.brush_behavior=patch.brush_behavior; pending_.brush_edits.clear();pending_.brush_structure.clear();}
  for(const auto& edit:patch.brush_structure) {
    if(core::apply_brush_structure(draft_.brush_behavior.write(),edit))pending_.brush_structure.push_back(edit);
  }
  if(!patch.brush_structure.empty())std::erase_if(pending_.brush_edits,[this](const auto& edit) {
    return !core::visit_brush_component(draft_.brush_behavior.get(),edit.field,[](auto&,double,double){return true;});
  });
  for(const auto& edit:patch.brush_edits) {
    if(!core::apply_brush_edit(draft_.brush_behavior.write(),edit))continue;
    std::erase_if(pending_.brush_edits,[&](const auto& old){return old.field==edit.field;});
    pending_.brush_edits.push_back(edit);
  }
}

bool BrushSettings::beginGesture() {
  if(gesture_)return true;
  before_=draft_;pending_before_=pending_;pending_changes_before_=pending_changes_;
  color_edits_before_=color_edits_;
  gesture_targets_=targets();gesture_=true;
  if(live_->isChecked() && !gesture_targets_.empty() && !document_edit_.begin("Edit Brush")){gesture_=false;return false;}
  return true;
}

bool BrushSettings::change(const core::AppearanceProperties& patch,bool continuous) {
  if(loading_)return true;
  if(!continuous)finish();
  if(!gesture_) {before_=draft_;pending_before_=pending_;pending_changes_before_=pending_changes_;color_edits_before_=color_edits_;}
  if(continuous && !beginGesture())return false;
  merge(patch); pending_changes_=true;
  (void)editor_.pencil.set_drawing_brush(draft_);
  if(live_->isChecked())return applyPending();
  refresh();return true;
}

bool BrushSettings::applyPending() {
  const auto selected=targets();
  const bool individual=!pending_.brush_structure.empty() || !pending_.brush_edits.empty();
  const bool transaction=(individual || !color_edits_.empty()) && !document_edit_ && !selected.empty();
  if(transaction && !apply_edit_.begin("Edit Brush Texture"))return false;
  core::ActionResult result{true,{}};
  if(individual) {
    for(const auto& target:selected) {
      const auto* entry=selected_brush_entry(editor_.session.document(),target); if(!entry)continue;
      auto patch=pending_; bool eligible=true;auto proposed=*entry;
      if(patch.brush_behavior)proposed.brush_behavior=*patch.brush_behavior;
      for(auto& edit:patch.brush_structure) {
        if(edit.action==core::BrushStructureAction::curve) {
          edit.mapping=targetBrushField(proposed,edit.mapping);
          const auto* mapping=core::brush_mapping(proposed.brush_behavior.get(),edit.mapping);
          if(!mapping){eligible=false;break;}
          for(auto& point:edit.points) {
            const auto old=std::ranges::find(edit.previous_points,point.id);
            const auto mapped=old==edit.previous_points.end() ? std::nullopt : core::corresponding_profile_index(
                std::size_t(old-edit.previous_points.begin()),edit.previous_points.size(),mapping->curve.size());
            if(mapped)point.id=mapping->curve[*mapped].id;
            else if(target!=selected.front())point.id=core::make_uuid_v7();
          }
        }
        if(!core::apply_brush_structure(proposed.brush_behavior.write(),edit)){eligible=false;break;}
      }
      for(auto& edit:patch.brush_edits) {
        edit.field=targetBrushField(proposed,edit.field);
        if(edit.field.empty()){eligible=false;break;}
      }
      if(!eligible) {result={false,"Brush curve point has no corresponding interior"};break;}
      result=editor_.appearance.set_appearance_properties({target},patch); if(!result.ok)break;
    }
  } else if(!selected.empty() && pending_!=core::AppearanceProperties{}) result=editor_.appearance.set_appearance_properties(selected,pending_);
  if(result.ok)result=applyColorEdits(selected);
  if(!result.ok) {
    apply_edit_.cancel();
    if(gesture_)cancel(); else {draft_=before_;pending_=pending_before_;pending_changes_=pending_changes_before_;color_edits_=color_edits_before_;(void)editor_.pencil.set_drawing_brush(draft_);refresh();}
    error(QString::fromStdString(result.message));
    return false;
  }
  apply_edit_.commit();
  pending_={};color_edits_.clear(); pending_changes_=false; refresh(); notify(gesture_); return true;
}

void BrushSettings::finish() {
  number_gesture_.clear();
  if(!std::exchange(gesture_,false))return;
  document_edit_.commit();
  gesture_targets_.clear(); notify();
  color_exposure_.clear();exposure_color_edits_.clear();
}

void BrushSettings::cancel() {
  number_gesture_.clear();
  if(!std::exchange(gesture_,false))return;
  document_edit_.cancel();
  draft_=before_; pending_=pending_before_; pending_changes_=pending_changes_before_;
  color_edits_=color_edits_before_;color_exposure_.clear();exposure_color_edits_.clear();
  (void)editor_.pencil.set_drawing_brush(draft_); gesture_targets_.clear(); refresh(); notify();
}

void BrushSettings::discardStaged() {
  if(!pending_changes_)return;
  pending_={};color_edits_.clear();pending_changes_=false;draft_=factory_;refresh();(void)editor_.pencil.set_drawing_brush(draft_);
}

void BrushSettings::captureSession() {
  for(const auto& target:targets())if(std::ranges::none_of(sessions_,[&](const auto& session){return session.target==target;}))
    sessions_.push_back({target,editor_.session.document(),editor_.session.document()});
}

bool BrushSettings::cancelSession() {
  cancel();
  if(!sessions_.empty()) {
    if(!apply_edit_.begin("Cancel Brush Settings"))return false;
    for(const auto& session:sessions_)
      if(!apply_edit_.check(editor_.pencil.restore_brush_settings(session.before,session.after,session.target)))return false;
    apply_edit_.commit();
  }
  sessions_.clear();pending_={};color_edits_.clear();pending_changes_=false;draft_=factory_;
  (void)editor_.pencil.set_drawing_brush(drawing_before_);if(callbacks_.changed)callbacks_.changed();return true;
}

bool BrushSettings::saveBrush() {
  finish();if(name_->text().trimmed().isEmpty()){name_->setFocus();error(QStringLiteral("Enter a brush name"));return false;}
  if(pending_changes_ && !applyPending())return false;
  if(!callbacks_.save || !callbacks_.save(name_->text().trimmed(),draft_))return false;
  sessions_.clear();drawing_before_=editor_.pencil.drawing_brush();factory_=draft_;captureSession();return true;
}

bool BrushSettings::keepBrushEdits() {
  finish();if(pending_changes_ && !applyPending())return false;
  sessions_.clear();drawing_before_=editor_.pencil.drawing_brush();factory_=draft_;
  if(callbacks_.kept)callbacks_.kept(draft_);
  return true;
}

bool BrushSettings::confirmClose() {
  finish();
  const bool on_stroke=!targets().empty();
  enum Choice { Keep=2, Save=3, Discard=4 };
  ProductDialog dialog(this,QStringLiteral("Close Brush Settings"),
      (on_stroke ? QStringLiteral("Keep these settings on the current stroke?") : QStringLiteral("Keep these settings for drawing?"))+
      QStringLiteral("\nKeeping changes does not add or update a brush in the library."),DialogTone::question,u"brush");
  dialog.setObjectName(QStringLiteral("BrushClosePrompt"));
  auto* keep=dialog.add_button(on_stroke ? QStringLiteral("Keep on Stroke") : QStringLiteral("Keep for Drawing"),Keep,ProductDialog::ButtonRole::primary);
  keep->setObjectName(QStringLiteral("BrushKeepChanges"));
  dialog.add_button(QStringLiteral("Save to Library"),Save)->setObjectName(QStringLiteral("BrushSaveToLibrary"));
  dialog.add_button(QStringLiteral("Discard"),Discard)->setObjectName(QStringLiteral("BrushDiscardChanges"));
  dialog.add_cancel_button();
  dialog.set_default_button(keep);
  const auto answer=dialog.exec();if(answer==Keep)return keepBrushEdits();
  return answer==Save ? saveBrush() : answer==Discard && cancelSession();
}

void BrushSettings::error(QString text) {if(callbacks_.failed)callbacks_.failed(std::move(text));}

void BrushSettings::queueUpdate(std::function<void()> update) {(building_texture_rows_ ? texture_updates_ : updates_).push_back(std::move(update));}

void BrushSettings::notify(bool preview) {
  if(preview && callbacks_.preview) {callbacks_.preview();return;}
  for(auto& session:sessions_)session.after=editor_.session.document();
  if(callbacks_.changed)callbacks_.changed();
}

std::optional<std::pair<core::Color,double>> BrushSettings::stagedColor(const core::AnimationPropertyAddress& address) const {
  auto color=address.owner.text().empty() ? std::optional{color_edits_.empty() ? draft_.color:color_stage_start_}
      : application::color_edit_value(editor_.session.displayed_document(),address);
  if(!color)return {};
  double hue=core::color_component_value(*color,core::ColorAnimationComponent::hue);
  bool unwrapped{};
  const auto& document=editor_.session.document();
  auto source=core::canonical_color_address(document,address);
  if(const auto* link=core::swatch_link(document,source))source=swatch_color_address(link->swatch);
  if(const auto* track=document.find_container_animation_track(source.owner,
      core::color_component_animation_property(source.property,core::ColorAnimationComponent::hue));track && track->enabled)
    if(const auto value=core::sample_track(*track,editor_.timeline.current_frame())) {hue=std::get<double>(*value);unwrapped=true;}
  for(const auto& edit:color_edits_) {
    if(const auto* replacement=std::get_if<core::Color>(&edit)) {
      color=*replacement;
      const auto next=core::color_component_value(*color,core::ColorAnimationComponent::hue);
      hue=unwrapped ? hue+core::color_hue_delta(hue,next,core::ColorHueRoute::shortest):next;
    }
    else if(const auto* component=std::get_if<ColorComponentEdit>(&edit)) {
      auto channels=core::animation_oklch(*color);
      const bool powerless=channels.chroma<1e-6;
      if(powerless) {
        if(!unwrapped)
          if(const auto hint=std::ranges::find(component->powerless_hues,address,&core::ColorComponentHueHint::color);
              hint!=component->powerless_hues.end())hue=hint->hue;
        channels.hue=hue;
      }
      if(component->component==core::ColorAnimationComponent::alpha)color->alpha=component->value;
      else {
        core::color_component(channels,component->component)=component->value;
        if(component->component==core::ColorAnimationComponent::hue) {hue=component->value;unwrapped=true;}
        if(!powerless || component->component!=core::ColorAnimationComponent::hue)
          color=core::color_in_space(core::animation_rgb(channels),color->space);
      }
    } else color=core::exposed_color(*color,std::get<double>(edit));
    if(!color || !core::valid_color(*color))return {};
  }
  return std::pair{*color,hue};
}

std::optional<core::Color> BrushSettings::colorValue(const core::AnimationPropertyAddress& address) const {
  const auto value=stagedColor(address);return value ? std::optional{value->first}:std::nullopt;
}

void BrushSettings::updateStagedColor() {
  const auto selected=addresses("color");
  if(const auto value=colorValue(selected.empty() ? core::AnimationPropertyAddress{}:selected.front()))draft_.color=*value;
  (void)editor_.pencil.set_drawing_brush(draft_);
}

void BrushSettings::appendColorEdit(ColorEdit edit) {
  if(color_edits_.empty())color_stage_start_=draft_.color;
  if(!color_edits_.empty() && std::holds_alternative<core::Color>(edit) &&
      std::holds_alternative<core::Color>(color_edits_.back()))color_edits_.pop_back();
  if(!color_edits_.empty())
    if(const auto* next=std::get_if<ColorComponentEdit>(&edit))
      if(const auto* previous=std::get_if<ColorComponentEdit>(&color_edits_.back());
          previous && previous->component==next->component)color_edits_.pop_back();
  color_edits_.push_back(std::move(edit));pending_changes_=true;updateStagedColor();
}

core::ActionResult BrushSettings::editColorComponent(const std::vector<core::AnimationPropertyAddress>& selected,
    core::ColorAnimationComponent component,double value,std::span<const core::ColorComponentHueHint> powerless_hues) {
  if(live_->isChecked() && !selected.empty())return editor_.colors.edit_color_component(selected,component,value,nullptr,powerless_hues);
  if(!core::valid_color_component_value(component,value))return {false,"Invalid color component value"};
  if(!beginGesture())return {false,"Could not begin Brush color edit"};
  appendColorEdit(ColorComponentEdit{component,value,{powerless_hues.begin(),powerless_hues.end()}});
  if(live_->isChecked() && !applyPending())return {false,"Could not apply Brush color edit"};
  return {true,{}};
}

void BrushSettings::beginColorExposure() {
  const auto selected=addresses("color");
  if(live_->isChecked() && !selected.empty()) {color_exposure_.begin(editor_,selected);return;}
  exposure_color_edits_=color_edits_;exposure_color_=draft_.color;
  exposure_pending_changes_=pending_changes_;
}

bool BrushSettings::previewColorExposure(double stops) {
  const auto selected=addresses("color");
  if(live_->isChecked() && !selected.empty()) {
    const auto result=color_exposure_.preview(editor_,stops);
    if(!result.ok)error(QString::fromStdString(result.message));return result.ok;
  }
  const auto previous=color_edits_;const auto previous_color=draft_.color;
  const bool previous_pending=pending_changes_;
  color_edits_=exposure_color_edits_;draft_.color=exposure_color_;pending_changes_=exposure_pending_changes_;
  if(stops!=0.0)appendColorEdit(stops);
  bool valid=selected.empty() ? colorValue({}).has_value():true;
  for(const auto& address:selected)valid &= colorValue(address).has_value();
  if(!valid) {
    color_edits_=previous;draft_.color=previous_color;pending_changes_=previous_pending;
    (void)editor_.pencil.set_drawing_brush(draft_);return false;
  }
  updateStagedColor();return true;
}

core::ActionResult BrushSettings::applyColorEdits(const std::vector<core::AppearanceEntrySelection>& selected) {
  if(selected.empty())return {true,{}};
  const auto colors=addresses("color");
  for(const auto& edit:color_edits_) {
    core::ActionResult result{true,{}};
    if(const auto* replacement=std::get_if<core::Color>(&edit))
      result=editor_.appearance.set_appearance_properties(selected,{.color=*replacement});
    else if(const auto* component=std::get_if<ColorComponentEdit>(&edit))
      result=editor_.colors.edit_color_component(colors,component->component,component->value,nullptr,component->powerless_hues);
    else {
      application::ColorExposureSession exposure;exposure.begin(editor_,colors);
      result=exposure.preview(editor_,std::get<double>(edit));
    }
    if(!result.ok)return result;
  }
  return {true,{}};
}

QString BrushSettings::pretty(std::string_view text) {
  QString result=QString::fromUtf8(text.data(),static_cast<qsizetype>(text.size()));
  result.replace('_',' '); if(!result.isEmpty())result[0]=result[0].toUpper(); return result;
}

ui::ScrubbableDoubleSpinBox* BrushSettings::makeNumber(const QString& label,const std::string& field,
    double low,double high,double initial,double scale,const QString& suffix,QWidget* parent) {
  auto* value=new ui::ScrubbableDoubleSpinBox(parent);
  value->setRange(low,high); value->setDecimals(2); value->setDefaultValue(initial);
  value->setSingleStep(1); value->setScrubStep(.1); value->setRangeIndicatorVisible(true);
  value->setSuffix(suffix); value->setAccessibleName(label); value->setMinimumWidth(96);
  value->setObjectName(QStringLiteral("Brush_%1").arg(QString::fromStdString(field)));
  bind(value,field,label);
  connect(value,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,value,field,scale](double amount){
    if(loading_)return;
    if(number_gesture_ && number_gesture_!=value)finish();
    number_gesture_=value;setValue(field,amount/scale,true);
  });
  // A late native FocusOut also emits editingFinished for an idle field. It
  // must not commit a newer picker/profile gesture owned by another control.
  connect(value,&QDoubleSpinBox::editingFinished,this,[this,value]{if(number_gesture_==value)finish();});
  value->setEditingCanceledCallback([this,value]{if(number_gesture_==value)cancel();});
  queueUpdate([this,value,field,scale] {
    const auto current=fieldValue(draft_,field); const bool is_mixed=mixed(field);
    value->setEnabled(current.has_value());
    set_numeric_mixed(*value,is_mixed,is_mixed || !current ? std::nullopt : std::optional{std::get<double>(*current)*scale});
  });
  return value;
}

ui::ScrubbableDoubleSpinBox* BrushSettings::number(const char* label,const char* field,double low,double high,
    double initial,double scale,const char* suffix) {
  auto* value=makeNumber(QString::fromUtf8(label),field,low,high,initial,scale,QString::fromUtf8(suffix),form_->parentWidget());
  form_->addRow(QString::fromUtf8(label),value); return value;
}

MixedStateCheckBox* BrushSettings::makeCheck(const QString& label,const std::string& field,bool initial,QWidget* parent) {
  auto* value=new MixedStateCheckBox(label,parent,initial);
  value->setAccessibleName(label); value->setObjectName(QStringLiteral("Brush_%1").arg(QString::fromStdString(field)));
  bind(value,field,label);
  connect(value,&QCheckBox::checkStateChanged,this,[this,field](Qt::CheckState state) {
    if(state!=Qt::PartiallyChecked)setValue(field,state==Qt::Checked,false);
  });
  queueUpdate([this,value,field] {
    const QSignalBlocker block(value); const auto current=fieldValue(draft_,field);
    value->setEnabled(current.has_value());
    value->setCheckState(mixed(field) ? Qt::PartiallyChecked : current && std::get<bool>(*current) ? Qt::Checked : Qt::Unchecked);
  });
  return value;
}

void BrushSettings::check(const char* label,const char* field,bool initial) {
  form_->addRow(makeCheck(QString::fromUtf8(label),field,initial,form_->parentWidget()));
}

QHBoxLayout* BrushSettings::row(QWidget* parent,int margins) {
  auto* layout=new QHBoxLayout(parent); layout->setContentsMargins(margins,margins,margins,margins);
  layout->setSpacing(10); return layout;
}

void BrushSettings::heading(const char* text) {
  form_->addRow(new AttributeGroupTitle(QString::fromUtf8(text),form_->parentWidget()));
}

void BrushSettings::columns(const char* base) {
  auto* widget=new QWidget(form_->parentWidget()); widget->setObjectName(QStringLiteral("BrushColumnHeader"));
  auto* layout=row(widget,6);
  auto* property=new QLabel(QStringLiteral("Property"),widget); layout->addWidget(property,1);
  for(const auto& column:std::array<std::pair<QString,int>,4>{{{QString::fromUtf8(base),104},{QStringLiteral("Control"),142},{QStringLiteral("Variation"),172},{QString{},24}}}) {
    auto* label=new QLabel(column.first,widget); label->setFixedWidth(column.second); layout->addWidget(label);
  }
  form_->addRow(widget);
}

void BrushSettings::parameter(const char* label,const char* field,double low,double high,double initial,
    double scale,const char* suffix,const std::string& mapping) {
  auto* widget=new QWidget(form_->parentWidget());
  auto* layout=row(widget,4);
  auto* caption=new QLabel(QString::fromUtf8(label),widget); caption->setMinimumWidth(118); layout->addWidget(caption);
  auto* slider=new QSlider(Qt::Horizontal,widget); slider->setRange(0,1000); slider->setMinimumWidth(90);
  slider->setMinimumHeight(26);slider->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  slider->setAccessibleName(QString::fromUtf8(label)+QStringLiteral(" slider"));
  slider->setObjectName(QStringLiteral("BrushSlider_%1").arg(QString::fromLatin1(field)));
  layout->addWidget(slider,1);
  auto* base=makeNumber(QString::fromUtf8(label),field,low,high,initial,scale,QString::fromUtf8(suffix),widget);
  base->setFixedWidth(104); layout->addWidget(base);
  const double slider_high=std::min(high,std::string_view(field)=="stroke_width" ? 200. : std::string_view(field)=="brush_angle" ? 360. : high);
  const double slider_low=std::max(low,std::string_view(field)=="brush_angle" ? -180. : low);
  bind_property_default(slider,initial,[this,field,scale](double value){setValue(field,value/scale,false);});
  bind(slider,field,QString::fromUtf8(label));
  // A Control replaces the Amount with its Minimum and Maximum.
  gate(slider,field,mapping);
  gate(base,field,mapping);
  slider->installEventFilter(this);
  connect(slider,&QSlider::valueChanged,this,[this,slider,base,slider_low,slider_high](int value) {
    base->setValue(std::lerp(slider_low,slider_high,value/1000.)); if(!slider->isSliderDown())finish();
  });
  connect(slider,&QSlider::sliderReleased,this,[this]{finish();});
  updates_.push_back([this,slider,base,field,slider_low,slider_high] {
    const QSignalBlocker block(slider); slider->setEnabled(base->isEnabled());
    slider->setValue(mixed(field) ? 0 : std::clamp(int((base->value()-slider_low)/(slider_high-slider_low)*1000),0,1000));
  });
  auto* control=makeMode<core::BrushControl>(QString::fromUtf8(label)+QStringLiteral(" control"),mapping+"control",widget);
  control->setFixedWidth(142); layout->addWidget(control);
  // Random spread below and above the value. Size spreads by a share of the
  // size, so it keeps its look when the brush is resized; the rest use the row's unit.
  const bool relative=std::string_view(field)=="stroke_width";
  const double spread_high=relative ? 1000 : std::max(std::abs(low),high);
  const double spread_scale=relative ? 100 : scale;
  const QString spread_suffix=relative ? QStringLiteral(" %") : QString::fromUtf8(suffix);
  auto* minus=makeNumber(QString::fromUtf8(label)+QStringLiteral(" variation below"),mapping+"variation_minus",0,
      relative ? 100 : spread_high,0,spread_scale,spread_suffix,widget);
  minus->setPrefix(QStringLiteral("− "));
  minus->setMinimumWidth(84);
  minus->setFixedWidth(84);
  bind_attribute_help(minus,relative ? QStringLiteral("BrushSettingSizeVariationMinus") : QStringLiteral("BrushSettingVariationMinus"));
  layout->addWidget(minus);
  auto* plus=makeNumber(QString::fromUtf8(label)+QStringLiteral(" variation above"),mapping+"variation_plus",0,
      spread_high,0,spread_scale,spread_suffix,widget);
  plus->setPrefix(QStringLiteral("+ "));
  plus->setMinimumWidth(84);
  plus->setFixedWidth(84);
  bind_attribute_help(plus,relative ? QStringLiteral("BrushSettingSizeVariationPlus") : QStringLiteral("BrushSettingVariationPlus"));
  layout->addWidget(plus);
  auto* expand=new QToolButton(widget); expand->setCheckable(true); expand->setFixedSize(24,30);
  expand->setArrowType(Qt::RightArrow); expand->setAccessibleName(QString::fromUtf8(label)+QStringLiteral(" response mapping"));
  expand->setObjectName(QStringLiteral("BrushExpand_%1").arg(QString::fromLatin1(field))); layout->addWidget(expand);
  form_->addRow(widget);
  // The response-mapping panel is built on its first expansion, below its row.
  auto* form=form_;
  connect(expand,&QToolButton::toggled,this,[=,this,panel=static_cast<QWidget*>(nullptr)](bool visible) mutable {
    if(visible && !panel) {
      panel=new QWidget(form->parentWidget()); panel->setObjectName(QStringLiteral("BrushMappingPanel"));
      auto* vertical=new QVBoxLayout(panel); vertical->setContentsMargins(14,8,12,8); vertical->setSpacing(6);
      vertical->setSizeConstraint(QLayout::SetMinimumSize);
      auto* title=new QLabel(panel); vertical->addWidget(title);
      auto* details=new QWidget(panel); auto* detail=row(details); vertical->addWidget(details);
      auto* curve_box=new QWidget(details); auto* curves=new QVBoxLayout(curve_box); curves->setContentsMargins(0,0,0,0); curves->setSpacing(3);
      auto* graph=mappingCurve(curve_box,QString::fromUtf8(label),mapping);curves->addWidget(graph);
      auto* axis=new QLabel(curve_box);axis->setAlignment(Qt::AlignCenter);curves->addWidget(axis);
      detail->addWidget(curve_box,1);
      auto* limits=new QWidget(details); auto* limit_form=new QFormLayout(limits); limit_form->setContentsMargins(0,0,0,0);
      const bool size=std::string_view(field)=="stroke_width";
      // Size limits are a share of the brush size and may exceed it, so a Control can grow the brush.
      const double map_scale=size ? 100:scale, map_low=size ? 0:low, map_high=size ? 1000:high;
      const auto map_suffix=size ? QStringLiteral(" %"):QString::fromUtf8(suffix);
      const auto default_mapping=fieldValue(core::AppearanceEntry{},mapping+"minimum");
      auto* minimum=makeNumber(QString::fromUtf8(label)+QStringLiteral(" minimum"),mapping+"minimum",map_low,map_high,
          default_mapping ? std::get<double>(*default_mapping)*map_scale:0,map_scale,map_suffix,limits);
      const auto max_default=fieldValue(core::AppearanceEntry{},mapping+"maximum");
      auto* maximum=makeNumber(QString::fromUtf8(label)+QStringLiteral(" maximum"),mapping+"maximum",map_low,map_high,
          max_default ? std::get<double>(*max_default)*map_scale:map_high,map_scale,map_suffix,limits);
      limit_form->addRow(QStringLiteral("Minimum:"),minimum); limit_form->addRow(QStringLiteral("Maximum:"),maximum);
      detail->addWidget(limits);
      auto* reset=new QPushButton(QStringLiteral("Reset curve"),details); reset->setObjectName(QStringLiteral("BrushResetCurve"));
      reset->setFlat(true); detail->addWidget(reset);
      connect(reset,&QPushButton::clicked,this,[graph]{graph->editValue(graph->defaultValue());});
      mappingInputs(vertical,panel,mapping);
      updates_.push_back([this,title,axis,limits,mapping,label=QString::fromUtf8(label)] {
        const auto* value=mappingValue(draft_,mapping);const auto mode=value ? value->control:core::BrushControl::none;
        title->setText(label+QStringLiteral(" · ")+pretty(core::stroke_animation_mode_name(mode))+QStringLiteral(" mapping"));
        axis->setText(mode==core::BrushControl::custom_curve ? QStringLiteral("Distance along stroke →"):
            pretty(core::stroke_animation_mode_name(mode))+QStringLiteral(" →"));
      });
      int form_row=0;QFormLayout::ItemRole role{};form->getWidgetPosition(widget,&form_row,&role);form->insertRow(form_row+1,panel);
    }
    if(panel) panel->setVisible(visible);
    expand->setArrowType(visible ? Qt::DownArrow:Qt::RightArrow);if(visible)refresh();
  });
}

void BrushSettings::channel(const char* label,const char* field,double low,double high,double initial,double scale,const char* suffix,std::size_t index) {
  parameter(label,field,low,high,initial,scale,suffix,"brush.mapping."+std::string(core::brush_channels[index])+'.');
}

}  // namespace vecto::ui::windows
