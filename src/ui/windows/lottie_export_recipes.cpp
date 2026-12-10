// LOTTIE-008: named delivery recipes, window-local recipe history and size budgets.
// Recipes configure the export job only; the document and its history never change.
#include "lottie_export_window_state.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtGui/QShortcut>
#include "product_dialog.hpp"
#include "lottie_export_widgets.hpp"
#include "output_named_presets.hpp"
#include "ui_icons.hpp"

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {return QString::fromUtf8(value.data(),qsizetype(value.size()));}
QString budget_text(std::size_t bytes) {return bytes?lottie_ui::byte_text(bytes):QStringLiteral("No budget");}
template<class T> void select(QComboBox* box,const T& value) {
  const int index=box->findData(QVariant::fromValue(value));if(index>=0)box->setCurrentIndex(index);
}
}
void LottieExportWindow::setup_recipes(QVBoxLayout* layout) {
  auto& s=*state_;
  auto* bar=new QWidget(this);bar->setProperty("lottieTransparent",true);
  auto* row=new QHBoxLayout(bar);row->setContentsMargins(8,0,8,0);row->setSpacing(8);
  const auto caption=[&](const QString& value,QWidget* buddy) {
    auto* label=new QLabel(value,bar);label->setProperty("tone","muted");label->setBuddy(buddy);return label;
  };
  s.recipe=new QComboBox(bar);s.recipe->setObjectName("LottieRecipe");s.recipe->setAccessibleName(QStringLiteral("Lottie export recipe"));
  s.recipe->setMinimumContentsLength(14);s.recipe->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  s.recipe->setToolTip(QStringLiteral("Named export recipes: target, quality, FPS, image delivery and size budget.\n"
      "Applying one edits only this export draft as one step of this window's Undo history."));
  const auto tool=[&](const char* name,const QString& tip,QStringView icon) {
    auto* button=new QPushButton(bar);button->setObjectName(name);button->setToolTip(tip);button->setAccessibleName(tip);
    button->setAutoDefault(false);button->setIcon(ui_icon(icon,{18,18},"#DADDD3",devicePixelRatioF()));button->setIconSize({18,18});return button;
  };
  s.save_recipe=new QPushButton(QStringLiteral("Save As…"),bar);s.save_recipe->setObjectName("LottieSaveRecipe");s.save_recipe->setAutoDefault(false);
  s.save_recipe->setToolTip(QStringLiteral("Save the current export settings as a named recipe in application preferences."));
  s.delete_recipe=tool("LottieDeleteRecipe",QStringLiteral("Delete the selected saved recipe"),u"trash-2");
  s.recipe_undo=tool("LottieRecipeUndo",QStringLiteral("Undo export setting change (Ctrl+Z)"),u"undo-2");
  s.recipe_redo=tool("LottieRecipeRedo",QStringLiteral("Redo export setting change (Ctrl+Shift+Z)"),u"redo-2");
  s.budget=new QComboBox(bar);s.budget->setObjectName("LottieBudget");s.budget->setAccessibleName(QStringLiteral("Lottie delivered size budget"));
  for(const auto bytes:application::lottie_budget_choices)s.budget->addItem(budget_text(bytes),qulonglong(bytes));
  s.budget->setToolTip(QStringLiteral("Delivered bytes (JSON plus sidecar files). Exceeding it measures alternatives;\n"
      "nothing is simplified unless you apply one."));
  row->addWidget(caption(QStringLiteral("Recipe"),s.recipe));row->addWidget(s.recipe,1);row->addWidget(s.save_recipe);
  row->addWidget(s.delete_recipe);row->addWidget(s.recipe_undo);row->addWidget(s.recipe_redo);row->addSpacing(12);
  row->addWidget(caption(QStringLiteral("Budget"),s.budget));row->addWidget(s.budget);row->addStretch(1);
  layout->addWidget(bar);
  s.budget_bar=new QWidget(this);s.budget_bar->setProperty("lottieTransparent",true);
  auto* measured=new QHBoxLayout(s.budget_bar);measured->setContentsMargins(8,0,8,0);measured->setSpacing(8);
  s.budget_state=new QLabel(s.budget_bar);s.budget_state->setObjectName("LottieBudgetState");s.budget_state->setWordWrap(true);
  s.budget_state->setTextFormat(Qt::PlainText);s.budget_state->setTextInteractionFlags(Qt::TextSelectableByMouse);
  s.choices=new QComboBox(s.budget_bar);s.choices->setObjectName("LottieBudgetChoices");s.choices->setAccessibleName(QStringLiteral("Measured budget choices"));
  s.apply_choice=new QPushButton(QStringLiteral("Apply choice"),s.budget_bar);s.apply_choice->setObjectName("LottieApplyChoice");s.apply_choice->setAutoDefault(false);
  s.apply_choice->setToolTip(QStringLiteral("Apply the measured alternative to the export draft (undoable in this window)."));
  measured->addWidget(s.budget_state,1);measured->addWidget(s.choices);measured->addWidget(s.apply_choice);
  layout->addWidget(s.budget_bar);
  s.recipes=load_lottie_recipes();
  for(auto* box:{s.target,s.quality,s.fps,s.delivery,s.budget})
    connect(box,&QComboBox::currentIndexChanged,this,&LottieExportWindow::draft_changed);
  connect(s.recipe,&QComboBox::activated,this,[this](int index) {
    auto& state=*state_;const int entry=state.recipe->itemData(index).toInt();
    if(entry>=0 && std::size_t(entry)<state.recipes.size())apply_recipe(state.recipes[std::size_t(entry)]);
  });
  connect(s.save_recipe,&QPushButton::clicked,this,[this] {
    auto& state=*state_;
    const auto name=prompt_text(this,QStringLiteral("Save Lottie Recipe"),QStringLiteral("Recipe name"),{},QStringLiteral("Save")).value_or(QString{}).trimmed();
    if(name.isEmpty())return;
    if(name.size()>80) {state.status->setText(QStringLiteral("Recipe names are limited to 80 characters."));return;}
    auto recipe=state.selected_recipe();recipe.name=name.toStdString();recipe.builtin=false;
    const auto existing=std::ranges::find(state.recipes,recipe.name,&application::LottieRecipe::name);
    if(existing!=state.recipes.end() && existing->builtin) {state.status->setText(QStringLiteral("Built-in recipes are read-only."));return;}
    if(existing!=state.recipes.end())*existing=recipe;
    else if(state.recipes.size()>=application::lottie_recipe_limit) {state.status->setText(QStringLiteral("At most 64 recipes are retained."));return;}
    else state.recipes.push_back(recipe);
    state.status->setText(save_lottie_recipes(state.recipes)?QStringLiteral("Saved recipe %1").arg(name):QStringLiteral("Recipe preferences could not be saved."));
    sync_recipes();
  });
  connect(s.delete_recipe,&QPushButton::clicked,this,[this] {
    auto& state=*state_;const int entry=state.recipe->currentData().toInt();
    if(entry<0 || std::size_t(entry)>=state.recipes.size() || state.recipes[std::size_t(entry)].builtin)return;
    state.recipes.erase(state.recipes.begin()+entry);save_lottie_recipes(state.recipes);sync_recipes();
  });
  connect(s.recipe_undo,&QPushButton::clicked,this,[this]{recipe_history(false);});
  connect(s.recipe_redo,&QPushButton::clicked,this,[this]{recipe_history(true);});
  auto* undo=new QShortcut(QKeySequence::Undo,this);undo->setContext(Qt::WindowShortcut);
  connect(undo,&QShortcut::activated,this,[this] {
    // Text-buffer undo keeps precedence inside an editable field.
    if(auto* edit=qobject_cast<QLineEdit*>(focusWidget());edit && edit->isUndoAvailable()) {edit->undo();return;}
    recipe_history(false);
  });
  auto* redo=new QShortcut(QKeySequence::Redo,this);redo->setContext(Qt::WindowShortcut);
  connect(redo,&QShortcut::activated,this,[this] {
    if(auto* edit=qobject_cast<QLineEdit*>(focusWidget());edit && edit->isRedoAvailable()) {edit->redo();return;}
    recipe_history(true);
  });
  connect(s.apply_choice,&QPushButton::clicked,this,[this] {
    auto& state=*state_;const int index=state.choices->currentIndex();
    if(!state.measurement || index<0 || std::size_t(index)>=state.measurement->choices.size())return;
    apply_recipe(state.measurement->choices[std::size_t(index)].recipe);
  });
  s.draft=s.selected_recipe();s.draft.name="Custom settings";sync_recipes();
}
void LottieExportWindow::sync_recipes() {
  auto& s=*state_;const QSignalBlocker block(s.recipe);s.recipe->clear();
  s.recipe->addItem(QStringLiteral("Custom settings"),-1);
  int current=0;
  for(std::size_t i=0;i<s.recipes.size();++i) {
    const auto& recipe=s.recipes[i];
    s.recipe->addItem(QString::fromStdString(recipe.name)+(recipe.builtin?QStringLiteral(" · built-in"):QString{}),int(i));
    s.recipe->setItemData(s.recipe->count()-1,QString::fromStdString(application::lottie_recipe_text(recipe)),Qt::ToolTipRole);
    if(!current && recipe.same_settings(s.draft))current=s.recipe->count()-1;
  }
  s.recipe->setCurrentIndex(current);
  const int entry=s.recipe->currentData().toInt();
  s.delete_recipe->setEnabled(entry>=0 && !s.recipes[std::size_t(entry)].builtin);
  s.recipe_undo->setEnabled(!s.undo.empty());s.recipe_redo->setEnabled(!s.redo.empty());
}
// One ordinary edit of any export setting is one local history step.
void LottieExportWindow::draft_changed() {
  auto& s=*state_;if(s.applying)return;
  auto next=s.selected_recipe();if(next.same_settings(s.draft))return;
  s.undo.push_back(s.draft);s.redo.clear();s.draft=std::move(next);
  sync_recipes();refresh_actions();analyze();
}
void LottieExportWindow::apply_recipe(const application::LottieRecipe& recipe) {
  auto& s=*state_;if(recipe.same_settings(s.draft)) {sync_recipes();return;}
  if(!application::find_lottie_profile(recipe.profile) ||
      application::find_lottie_profile(recipe.profile)->status!=application::LottieProfileStatus::desktop_qualified) {
    s.status->setText(QStringLiteral("Recipe target is not a qualified profile; nothing was changed."));sync_recipes();return;
  }
  s.undo.push_back(s.draft);s.redo.clear();
  s.applying=true;
  select(s.target,QString::fromStdString(recipe.profile));select(s.quality,int(recipe.quality));select(s.fps,recipe.fps);
  select(s.delivery,int(recipe.delivery));select(s.budget,qulonglong(recipe.budget_bytes));
  s.applying=false;s.draft=s.selected_recipe();
  sync_recipes();refresh_actions();analyze();
}
void LottieExportWindow::recipe_history(bool forward) {
  auto& s=*state_;auto& from=forward?s.redo:s.undo;auto& to=forward?s.undo:s.redo;
  if(from.empty())return;
  auto target=from.back();from.pop_back();to.push_back(s.draft);
  s.applying=true;
  select(s.target,QString::fromStdString(target.profile));select(s.quality,int(target.quality));select(s.fps,target.fps);
  select(s.delivery,int(target.delivery));select(s.budget,qulonglong(target.budget_bytes));
  s.applying=false;s.draft.raster_density=target.raster_density;s.draft.excluded=target.excluded;s.draft=s.selected_recipe();
  sync_recipes();refresh_actions();analyze();details();
}
void LottieExportWindow::refresh_budget() {
  auto& s=*state_;
  const bool ready=s.candidate && s.candidate->exportable() && s.measurement;
  const auto budget=s.candidate_recipe.budget_bytes;
  s.budget_bar->setVisible(ready);if(!ready)return;
  const auto delivered=application::lottie_delivered_bytes(*s.candidate);
  const auto* profile=application::find_lottie_profile(s.candidate_recipe.profile);
  auto line=QStringLiteral("Delivered %1 (JSON %2%3) · Transfer %4 (%5)")
      .arg(lottie_ui::byte_text(delivered),lottie_ui::byte_text(s.candidate->json.size()),
          s.candidate->sidecar_bytes()?QStringLiteral(" + %1 sidecar").arg(lottie_ui::byte_text(s.candidate->sidecar_bytes())):QString{},
          lottie_ui::byte_text(s.measurement->transfer_bytes),QString::fromStdString(s.measurement->transfer_method));
  if(profile)line+=QStringLiteral(" · %1 %2").arg(text(profile->player),text(profile->version));
  if(budget && delivered>budget)
    line=QStringLiteral("Over budget: %1 exceeds %2. Measured choices are offered; nothing was simplified.\n").arg(lottie_ui::byte_text(delivered),budget_text(budget))+line;
  else if(budget)line=QStringLiteral("Within budget %1 · ").arg(budget_text(budget))+line;
  s.budget_state->setText(line);
  s.choices->clear();
  for(const auto& choice:s.measurement->choices)
    s.choices->addItem(QStringLiteral("%1 — %2 · %3").arg(QString::fromStdString(choice.label),lottie_ui::byte_text(choice.bytes),
        !choice.exportable?QStringLiteral("blocked"):choice.within?QStringLiteral("within budget"):QStringLiteral("over budget")));
  s.choices->setVisible(!s.measurement->choices.empty());s.apply_choice->setVisible(!s.measurement->choices.empty());
  s.apply_choice->setEnabled(!s.busy && !s.measurement->choices.empty());
}
} // namespace vecto::ui::windows
