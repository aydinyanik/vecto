#include "material_artwork_smoke.hpp"
#include <cstdio>
#include "material_texture_overlay.hpp"
#include "ui_canvas_theme.hpp"
#include "automation_controls_smoke.hpp"
#include "constraint_tag_controls.hpp"
#include "swatch_chip_grid.hpp"
#include "attribute_help.hpp"
#include "material_texture_source.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/automation_materials.hpp"
#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include <QtGui/QHelpEvent>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include "desktop_window.hpp"
#include "../desktop/attributes_panel.hpp"
#include "../desktop/appearance_quick_fields.hpp"
#include "appearance_quick_control.hpp"
#include "color_picker_widgets.hpp"
#include "ui_theme.hpp"
#include "vecto/core/document_properties.hpp"
#include <QtWidgets/QListWidget>
#include "vecto/core/property_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "../numeric_field.hpp"
#include <QtGui/QAccessible>
#include <QtGui/QPainter>
#include <QtWidgets/QTabBar>
#include <QtCore/QEventLoop>
#include <stdexcept>
namespace vecto_desktop {
namespace {
using namespace vecto::core;
using namespace vecto::ui::windows;
void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
void settle(int milliseconds = 20) {
  QEventLoop loop;
  QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
  loop.exec();
}
void key(QWidget& field, int code, Qt::KeyboardModifiers modifiers = {}, QString text = {}) {
  QKeyEvent press(QEvent::KeyPress, code, modifiers, text);
  QKeyEvent release(QEvent::KeyRelease, code, modifiers, text);
  QApplication::sendEvent(&field, &press); QApplication::sendEvent(&field, &release);
}
void click(QWidget& field, Qt::KeyboardModifiers modifiers = {}) {
  const QPointF local(field.rect().center());
  const QPointF global(field.mapToGlobal(local.toPoint()));
  QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, modifiers);
  QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, modifiers);
  QApplication::sendEvent(&field, &press); QApplication::sendEvent(&field, &release);
  settle();
}
void edit(QDoubleSpinBox& field, double value) {
  require(field.isVisible() && field.isEnabled(),
      qPrintable(QString("Numeric production field is not exposed: %1 parent=%2 visible=%3 enabled=%4")
          .arg(field.objectName(), field.parentWidget() ? field.parentWidget()->objectName() : QString{})
          .arg(field.isVisible()).arg(field.isEnabled())));
  field.setFocus(Qt::OtherFocusReason); settle();
  auto* text = field.findChild<QLineEdit*>();
  require(text != nullptr, "Numeric field has no editor");
  key(*text, Qt::Key_A, Qt::ControlModifier);
  key(*text, 0, {}, QString::number(value));
  key(*text, Qt::Key_Return);
  field.clearFocus(); settle();
}
QAction* action(QMenu& menu, const QString& name) {
  for (auto* candidate : menu.actions()) {
    if (candidate->text() == name) return candidate;
    if (candidate->menu()) if (auto* found = action(*candidate->menu(), name)) return found;
  }
  return nullptr;
}
void menu_command(QWidget& field, const QString& name) {
  bool invoked{};
  QString observed = QString("visible=%1 enabled=%2 reset=%3").arg(field.isVisible()).arg(field.isEnabled()).arg(field.property("hasPropertyReset").toBool());
  QTimer::singleShot(20, &field, [&] {
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    if (!menu) { observed += " no popup"; return; }
    for (auto* item : menu->actions()) observed += " [" + item->text() + (item->isEnabled() ? "]" : " disabled]");
    if (auto* selected = action(*menu, name); selected && selected->isEnabled()) {
      selected->trigger(); invoked = true;
    }
    menu->close();
  });
  QContextMenuEvent event(QContextMenuEvent::Mouse, field.rect().center(),
                         field.mapToGlobal(field.rect().center()));
  QApplication::sendEvent(&field, &event);
  settle(50);
  require(invoked, qPrintable(QStringLiteral("Missing field menu action: ") + name + " " + observed));
}
double base(const Document& document, const Uuid& owner, std::string_view property) {
  const auto value = animation_base_value(document, owner, property);
  require(value && std::holds_alternative<double>(*value), "Missing numeric authored base");
  return std::get<double>(*value);
}
const AnimationTrack& track(const Document& document, const Uuid& owner, std::string_view property) {
  const auto* value = document.find_base_animation_track(owner, property);
  require(value != nullptr, "Missing field-authored animation track");
  return *value;
}
void keyed(const Document& document, const Uuid& owner, std::string_view property, double frame, double value) {
  const auto& animation = track(document, owner, property);
  const auto found = std::ranges::find_if(animation.keys, [frame](const auto& item) { return item.frame == frame; });
  require(found != animation.keys.end() && std::get<double>(found->value) == value, "Field edit did not author the expected key");
}
void accessible(QWidget& field) {
  auto* interface = QAccessible::queryAccessibleInterface(&field);
  require(interface && !interface->text(QAccessible::Name).isEmpty(),
      qPrintable(QString("Authored field %1 lacks an accessible name").arg(field.objectName())));
  require(field.accessibleDescription().contains("key", Qt::CaseInsensitive),
      qPrintable(QString("Field %1 (%2) lacks accessible animation feedback: %3")
          .arg(field.objectName(), field.accessibleName(), field.accessibleDescription())));
}
}  // namespace
QJsonObject AutomationControlsSmoke::material_artwork(VectoWindow& window,const QDir& directory) {
  return material_artwork_smoke(window,directory);
}
QJsonObject AutomationControlsSmoke::material_tags(VectoWindow& window, const QDir& directory) {
  auto& editor = window.editor();
  // The same production UI case can run without a bridge endpoint in a sandbox.
  if (editor.session.document().surface_materials.all().tags.empty()) {
    Document fixture;
    auto source = std::make_shared<GltfSource>(); source->fingerprint = std::string(64, 'd');
    source->materials.resize(1); source->meshes.resize(1); source->meshes[0].primitives.resize(1);
    source->meshes[0].primitives[0].material = 0;
    source->nodes.resize(1); source->nodes[0].name = "Mesh"; source->nodes[0].mesh = 0;
    source->scenes.push_back({"Scene", {0}});
    ImageIntent image; image.asset = make_uuid_v7(); image.locator = "material-ui.glb";
    image.digest = source->fingerprint; image.gltf.emplace(); image.gltf->clip = -1; image.gltf_source = source;
    const auto reference = fixture.raster.create_image({fixture.artboard().id, {}, 0}, image);
    std::string error; require(reconcile_gltf_hierarchy(fixture, reference, error), "Seed Material UI hierarchy");
    const auto file = directory.filePath("material-ui.vecto").toStdString();
    require(DocumentCodec::write_atomic(file, fixture).ok && editor.session.open(file).ok, "Open Material UI fixture");
  }
  const auto assignments = editor.session.document().surface_materials.all().tags;
  require(!assignments.empty(), "Material fixture has no tags");
  const auto tag = assignments.front();
  const auto described = editor.automation.describe_materials({}, { });
  require(!described.refusal && !described.materials.empty() && !described.tags.empty(), "Native Material describe omitted fixture");
  auto* tree = window.object_manager_->tree();
  window.resize(1600, 1000); window.raise(); window.activateWindow();
  const auto refresh = [&] { window.canvas().submit_scene(); window.sync_panels({}); settle(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); };
  for (auto* bar : window.findChildren<QTabBar*>())
    for (int i = 0; i < bar->count(); ++i)
      if (bar->tabText(i).startsWith("Object")) bar->setCurrentIndex(i);
  refresh(); tree->expandAll(); settle();
  const auto parent = tree->hierarchyModel().rowIndex(tag.owner);
  QPersistentModelIndex row;
  for (int i = 0; i < tree->model()->rowCount(parent); ++i) {
    const auto candidate = tree->model()->index(i, 0, parent);
    if (candidate.data(Qt::UserRole).toString() == QString::fromStdString(tag.id.text())) row = candidate;
  }
  require(row.isValid(), "Material tag is missing from Object Manager");
  tree->scrollTo(row); settle();
  const auto visible = tree->visualRect(row).intersected(tree->viewport()->rect());
  require(!visible.isEmpty(), "Material row has no visible hit area");
  const QPointF local(QPoint(std::min(visible.right(), hierarchy_control_x(kHierarchyNameLeft, row.data(kHierarchyDepthRole).toInt()) + 24), visible.center().y())),
      global(tree->viewport()->mapToGlobal(local.toPoint()));
  require(tree->indexAt(local.toPoint()) == row, "Material row hit-test mismatch");
  QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  require(tree->isVisible() && tree->isEnabled(), "Object Manager must be visible and enabled");
  require(window.grab().save(directory.filePath("material-before-click.png")), "Save Material hit-test evidence");
  QApplication::sendEvent(tree->viewport(), &press);
  QApplication::sendEvent(tree->viewport(), &release);
  refresh();
  require(editor.constraints.selected_tags() == std::vector<Uuid>{tag.id},
      qPrintable(QString("Material click did not select tag: row kind=%1 selected=%2")
          .arg(row.data(Qt::UserRole + 1).toString()).arg(editor.constraints.selected_tags().size())));
  for (auto* bar : window.findChildren<QTabBar*>())
    for (int i = 0; i < bar->count(); ++i) if (bar->tabText(i) == "Attributes") bar->setCurrentIndex(i);
  auto* tabs = window.attributes_panel_->tabs();
  require(tabs->count() == 3 && tabs->tabText(0) == "Basic" && tabs->tabText(1) == "Tag" && tabs->tabText(2)=="Mapping", "Material Attributes must be Basic/Tag/Mapping");
  tabs->setCurrentIndex(2);refresh();
  require(tabs->currentIndex() == 2, "Material Mapping tab must remain selected after refresh");
  auto* mapping_rotation=dynamic_cast<vecto::ui::NumericField*>(tabs->findChild<QWidget*>("MaterialMappingsurface_material_tag.*.mapping.rotation"));
  require(mapping_rotation && mapping_rotation->editor()->property("scrubbableNumeric").toBool(),"Mapping rotation uses shared scrub");
  const auto mapping_address="surface_material_tag."+tag.id.text()+".mapping.rotation";
  edit(*mapping_rotation->editor(),45);refresh();
  require(base(editor.session.document(),tag.owner,mapping_address)==45,"Production mapping edit");
  require(editor.session.undo().ok,"Undo production mapping");refresh();
  click(*mapping_rotation->editor(),Qt::AltModifier);refresh();
  require(editor.timeline.set_current_frame(10).ok,"Mapping UI seek");refresh();
  edit(*mapping_rotation->editor(),90);refresh();
  require(base(editor.session.document(),tag.owner,mapping_address)==0,"Mapping UI preserves base");
  const auto count=tabs->findChildren<QWidget*>().size();
  for(int frame=0;frame<12;++frame) {
    require(editor.timeline.set_current_frame(frame).ok,"Mapping retained seek");
    window.sync_panels({});
    require(dynamic_cast<vecto::ui::NumericField*>(tabs->findChild<QWidget*>("MaterialMappingsurface_material_tag.*.mapping.rotation"))==mapping_rotation &&
      tabs->findChildren<QWidget*>().size()==count,"Mapping scrub preserves widget identity");
  }
  require(tabs->grab().save(directory.filePath("material-mapping.png")),"Save Mapping evidence");
  require(editor.session.undo().ok && editor.session.undo().ok,"Restore mapping UI keys");refresh();
  require(editor.timeline.set_current_frame(0).ok,"Restore Mapping UI frame");refresh();
  // Fields on Mapping drive these rows directly; each row is a shared scrub with live help.
  for(const auto* axis:{"offset_u","offset_v","rotation","scale_u","scale_v"}) {
  auto* amount=dynamic_cast<vecto::ui::NumericField*>(tabs->findChild<QWidget*>(QString("MaterialMappingsurface_material_tag.*.mapping.%1").arg(axis)));
  require(amount && amount->editor()->property("scrubbableNumeric").toBool(),"Mapping row uses shared scrub");
  require(!attribute_help_text(amount).isEmpty(),"Mapping row help missing");
  QHelpEvent amount_hover(QEvent::ToolTip,amount->editor()->rect().center(),amount->editor()->mapToGlobal(amount->editor()->rect().center()));
  QApplication::sendEvent(amount->editor()->findChild<QLineEdit*>(),&amount_hover);settle();
  require(QToolTip::text().contains(attribute_help_text(amount)),"Mapping row editor hover missing");QToolTip::hideText();
  edit(*amount->editor(),.125);refresh();const auto* edited_tag=editor.session.document().surface_materials.find_tag(tag.id);
  const auto& m=edited_tag->mapping;const std::string_view a(axis);
  require((a=="offset_u"?m.offset[0]:a=="offset_v"?m.offset[1]:a=="rotation"?m.rotation:a=="scale_u"?m.scale[0]:m.scale[1])==.125,"Mapping row production edit");
  require(editor.session.undo().ok,"Mapping row production undo");refresh();
  }
  tabs->setCurrentIndex(1); refresh();
  for (const auto* name : {"surface_material_tag.material", "surface_material_tag.surface"}) {
    auto* field = tabs->findChild<QWidget*>(name);
    require(field && field->isVisible() && field->isEnabled(), "Material link/Surface must be editable reference pickers");
    require(!attribute_help_text(field).isEmpty(), "Reference picker help missing");
    auto* value = field->findChild<QLabel*>("SdfObjectReferenceValue");
    require(value, "Reference picker value surface missing");
    QHelpEvent hover(QEvent::ToolTip, value->rect().center(), value->mapToGlobal(value->rect().center()));
    QApplication::sendEvent(value, &hover); settle();
    require(QToolTip::text().contains(attribute_help_text(field)), "Reference hover missing");
    QToolTip::hideText();
  }
  const auto choose=[&](const char* field_name,const char* choice) {
    auto* field=tabs->findChild<QWidget*>(field_name);
    auto* picker=field?field->findChild<QToolButton*>("SdfObjectReferenceSample"):nullptr;
    require(picker,"Material reference picker button missing");
    bool picked{};
    QTimer::singleShot(20,picker,[&] {
      auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if(!menu)return;
      if(auto* item=action(*menu,choice)) {menu->setActiveAction(item);picked=true;key(*menu,Qt::Key_Return);}
      else menu->close();
    });
    click(*picker);refresh();require(picked,"Material provider did not offer choice");
  };
  choose("surface_material_tag.material","No Material");
  require(editor.session.document().surface_materials.find_tag(tag.id)->material.empty(),"Picker did not clear Material link");
  require(editor.session.undo().ok,"Undo picker Material link");refresh();
  choose("surface_material_tag.surface","All Slots");
  require(!editor.session.document().surface_materials.find_tag(tag.id)->slot,"Surface picker did not choose All Slots");
  require(editor.session.undo().ok,"Undo picker Surface");refresh();
  auto* unique=tabs->findChild<QPushButton*>("surface_material_tag.make_unique");
  require(unique && unique->isVisible() && !attribute_help_text(unique).isEmpty(),"Make Unique button/help missing");
  click(*unique);refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id)->material!=tag.material,"Make Unique did not isolate tag");
  require(tabs->tabText(1)=="Surface","Make Unique did not select Material Attributes");
  require(editor.session.undo_label()=="Make Material Unique",qPrintable(QString("Unexpected history after Make Unique: %1").arg(QString::fromStdString(std::string(editor.session.undo_label())))));
  require(editor.session.undo().ok,"Undo production Make Unique");
  require(editor.session.document().surface_materials.find_tag(tag.id)->material==tag.material,"Production Make Unique undo did not restore link");
  require(editor.constraints.select_tags({tag.id}).ok,"Reselect Material tag");refresh();tabs->setCurrentIndex(1);refresh();
  require(tabs->grab().save(directory.filePath("material-tag.png")), "Save Material Tag evidence");
  tabs->setCurrentIndex(2); refresh();
  auto* create_field=tabs->findChild<QPushButton*>("CreateAndAssignField");
  require(create_field && create_field->isEnabled(),"Mapping Field creation missing");
  // Mapping nests the Field stack in scroll areas. A short inspector can clip
  // this button completely; expose it as a user would before delivering input.
  for(auto* parent=create_field->parentWidget();parent;parent=parent->parentWidget())
    if(auto* scroll=qobject_cast<QScrollArea*>(parent)) {scroll->ensureWidgetVisible(create_field);settle();}
  require(create_field->visibleRegion().contains(create_field->rect().center()),"Mapping Field creation has no visible hit area");
  const auto field_count=editor.session.document().surface_materials.find_tag(tag.id)->fields.size();
  click(*create_field); refresh();
  require(editor.constraints.select_tags({tag.id}).ok,"Restore tag after Field creation"); refresh();
  require(!editor.session.document().surface_materials.find_tag(tag.id)->fields.empty(),"Mapping Field stack empty");
  require(editor.session.document().surface_materials.find_tag(tag.id)->fields.size()==field_count+1,"Mapping Field creation did not append an assignment");
  auto vector_layers=editor.session.document().surface_materials.find_tag(tag.id)->fields;
  vector_layers.back().mode=FieldLayerMode::value;vector_layers.back().value_type=FieldValueType::scalar;
  vector_layers.back().target_properties={"surface_material_tag."+tag.id.text()+".mapping.position"};
  require(editor.fields.set_field_layer_lists({{tag.id,vector_layers}}).ok,"Configure shared Vector2 controls");tabs->setCurrentIndex(2);refresh();
  auto* layers=tabs->widget(2)->findChild<QTreeWidget*>("FieldLayerList");window.grab().save(directory.filePath("vector2-diagnostic.png"));require(layers && layers->topLevelItemCount(),qPrintable(QString("Mapping Field list: exists=%1 rows=%2 tabs=%3 page=%4 selectedTags=%5 fields=%6 trees=%7").arg(bool(layers)).arg(layers?layers->topLevelItemCount():-1).arg(tabs->count()).arg(tabs->tabText(2)).arg(editor.constraints.selected_tags().size()).arg(editor.session.document().surface_materials.find_tag(tag.id)->fields.size()).arg(tabs->findChildren<QTreeWidget*>("FieldLayerList").size())));layers->setCurrentItem(layers->topLevelItem(layers->topLevelItemCount()-1));settle();
  auto* vector_type=tabs->widget(2)->findChild<QComboBox*>("FieldLayer_value_type");require(vector_type,"Shared Vector2 type missing");
  vector_type->setFocus();key(*vector_type,Qt::Key_Down);refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id)->fields.back().value_type==FieldValueType::vector2,"Vector2 type keyboard edit");
  tabs->setCurrentIndex(0); refresh();
  auto* enabled = tabs->findChild<QCheckBox*>("constraint_tag.enabled");
  require(enabled && enabled->isVisible() && enabled->isChecked(), qPrintable(QString("Material Basic Enabled missing: exists=%1 visible=%2 checked=%3 authored=%4 selectedTags=%5 currentTab=%6")
    .arg(bool(enabled)).arg(enabled && enabled->isVisible()).arg(enabled && enabled->isChecked())
    .arg(editor.session.document().surface_materials.find_tag(tag.id)->enabled).arg(editor.constraints.selected_tags().size()).arg(tabs->tabText(tabs->currentIndex()))));
  require(tabs->grab().save(directory.filePath("material-basic.png")), "Save Material Basic evidence");
  enabled->setFocus(); key(*enabled, Qt::Key_Space); refresh();
  require(!editor.session.document().surface_materials.find_tag(tag.id)->enabled, "Enabled did not edit the tag");
  require(editor.session.undo().ok, "Undo Material Enabled"); refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id)->enabled, "Undo did not restore authored Enabled");
  require(tabs->findChild<QCheckBox*>("constraint_tag.enabled") == enabled && enabled->isChecked(), "Undo did not refresh retained Enabled");
  click(*enabled, Qt::AltModifier); refresh();
  const auto address = editor.constraints.enabled_address(tag.id);
  require(editor.session.document().find_base_animation_track(tag.owner, address.property), "Alt-click did not key Material Enabled");
  require(editor.timeline.set_current_frame(10).ok, "Seek keyed Material edit"); refresh();
  enabled->setFocus(); key(*enabled, Qt::Key_Space); refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id)->enabled &&
      !editor.session.displayed_document().surface_materials.find_tag(tag.id)->enabled, "Tracked Enabled edit baked base intent");
  menu_command(*enabled, "Reset to Default"); refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id)->enabled &&
      editor.session.displayed_document().surface_materials.find_tag(tag.id)->enabled, "Enabled reset failed to use the active track");
  for (int frame = 0; frame < 12; ++frame) {
    require(editor.timeline.set_current_frame(frame).ok, "Seek Material key"); refresh();
    require(tabs->findChild<QCheckBox*>("constraint_tag.enabled") == enabled, "Scrubbing rebuilt Material Basic");
  }
  SettingsWindow settings(&window); settings.show(); settle();
  auto* sections = settings.findChild<QListWidget*>("SettingsSections");
  require(sections, "Missing Settings navigation"); sections->setCurrentRow(1); settle();
  auto* theme = settings.findChild<QComboBox*>("InterfaceTheme");
  auto* apply = settings.findChild<QPushButton*>("ApplyTheme");
  require(theme && apply, "Missing live theme controls");
  for (const auto& option : ui_themes) {
    theme->setCurrentIndex(theme->findData(static_cast<int>(option.theme))); apply->click(); settle();
    require(ui_theme() == option.theme, "Material controls live theme was not applied");
    settings.hide(); refresh();
    require(tabs->findChild<QCheckBox*>("constraint_tag.enabled") == enabled, "Theme switch rebuilt Material Basic");
    QHelpEvent hover(QEvent::ToolTip, enabled->rect().center(), enabled->mapToGlobal(enabled->rect().center()));
    QApplication::sendEvent(enabled, &hover); settle();
    require(QToolTip::text().contains("assignment"), "Material Enabled hover missing"); QToolTip::hideText();
    tabs->setCurrentIndex(1);refresh();
    for(const auto* name:{"surface_material_tag.material","surface_material_tag.surface","surface_material_tag.make_unique"}) {
      auto* field=tabs->findChild<QWidget*>(name);require(field && field->isVisible(),"Material command hidden after theme switch");
      QHelpEvent command_hover(QEvent::ToolTip,field->rect().center(),field->mapToGlobal(field->rect().center()));
      QApplication::sendEvent(field,&command_hover);settle();
      require(QToolTip::text().contains(attribute_help_text(field)),"Material command hover missing after theme switch");QToolTip::hideText();
    }
    tabs->setCurrentIndex(2);refresh();
    auto* mapping=tabs->findChild<QScrollArea*>("MaterialTagMapping");
    require(mapping,"Mapping page missing after theme switch");
    for(const auto& definition:property_definitions())if(definition.id.starts_with("surface_material_tag.*.mapping.")) {
      const auto id=QString::fromUtf8(definition.id.data(),int(definition.id.size()));
      QWidget* field{};
      if(definition.type==PropertyType::number) {
        auto* mapping_field=dynamic_cast<vecto::ui::NumericField*>(mapping->findChild<QWidget*>("MaterialMapping"+id));
        require(mapping_field && mapping_field->editor()->property("scrubbableNumeric").toBool(),"Every mapping numeric is shared scrub");
        field=mapping_field->editor();
      } else field=mapping->findChild<QComboBox*>(id);
      require(field && field->isVisible() && field->isEnabled() && !attribute_help_text(field).isEmpty(),
          "Every mapping control must be exposed with help");
      mapping->ensureWidgetVisible(field);settle();
      // Visit authored controls and numeric text editors, not the hidden
      // animationFieldBinding controller children that cannot receive hover.
      const auto hover_field=[&](QWidget* target) {
        QHelpEvent hover(QEvent::ToolTip,target->rect().center(),target->mapToGlobal(target->rect().center()));
        QApplication::sendEvent(target,&hover);settle();
        const auto expected=attribute_help_tooltip(field);
        require(!expected.isEmpty() && QToolTip::text()==expected,
            qPrintable(QString("Mapping hover delivery: %1 (%2)").arg(id,target->metaObject()->className())));
        QToolTip::hideText();
      };
      hover_field(field);
      if(auto* child=field->findChild<QLineEdit*>())hover_field(child);
    }
    for(const auto* name:{"CreateFieldType","AssignExistingField","CreateAndAssignField","CreateFieldTargets",
        "AddFieldLayer","FieldLayerList","FieldLayerMode","FieldLayerSpatialMapping","FieldAssignmentBlend","FieldLayer_strength",
        "FieldLayer_value_type","FieldLayer_vector_low.x","FieldLayer_vector_low.y","FieldLayer_vector_high.x","FieldLayer_vector_high.y"}) {
      auto* field=mapping->findChild<QWidget*>(name);
      require(field && field->isVisible(),qPrintable(QString("Mapping stack control missing: %1").arg(name)));
      if(auto* row=dynamic_cast<vecto::ui::NumericField*>(field))field=row->editor();
      mapping->ensureWidgetVisible(field);settle();
      const auto check_help=[&](QWidget* target) {
        require(!attribute_help_text(field).isEmpty(),"Mapping stack description missing");
        QHelpEvent event(QEvent::ToolTip,target->rect().center(),target->mapToGlobal(target->rect().center()));
        QApplication::sendEvent(target,&event);settle();
        require(QToolTip::text()==attribute_help_tooltip(field),qPrintable(QString("Mapping stack hover: %1").arg(name)));
        QToolTip::hideText();
      };
      check_help(field);
      if(auto* child=field->findChild<QLineEdit*>())check_help(child);
      if(auto* list=qobject_cast<QTreeWidget*>(field)) {
        require(list->topLevelItemCount()>0,"Mapping stack row missing");
        for(auto* button:list->findChildren<QToolButton*>())if(button->isVisible()) {
          require(!attribute_help_text(button).isEmpty(),"Mapping stack row help missing");
          QHelpEvent event(QEvent::ToolTip,button->rect().center(),button->mapToGlobal(button->rect().center()));
          QApplication::sendEvent(button,&event);settle();
          require(QToolTip::text()==attribute_help_tooltip(button),"Mapping stack row hover missing");QToolTip::hideText();
        }
      }
    }
    tabs->setCurrentIndex(0);refresh();
    settings.show(); settle();
  }
  theme->setCurrentIndex(theme->findData(static_cast<int>(UiTheme::Dark))); apply->click(); settings.hide();
  require(editor.timeline.set_current_frame(0).ok, "Restore Material frame"); refresh();
  tree->setFocus(); key(*tree, Qt::Key_Delete); refresh();
  require(!editor.session.document().surface_materials.find_tag(tag.id) && editor.session.document().contains_node(tag.owner), "Delete removed owner or kept tag");
  require(editor.session.undo().ok, "Undo Material Delete"); refresh();
  require(editor.session.document().surface_materials.find_tag(tag.id) &&
      editor.session.document().find_base_animation_track(tag.owner, address.property), "Undo did not restore tag and animation");
  // Materials is optional and hidden in a fresh workspace. Open it through the
  // production View > Panels action, just as a user does.
  auto* show_materials = window.findChild<QAction*>("ShowPanel_materials");
  require(show_materials && show_materials->isEnabled(), "Materials panel action must be available");
  show_materials->trigger();
  refresh();
  SwatchChipGrid* materials{};
  int material_chip=-1;
  for(auto* widget:window.attributes_panel_->materials_panel()->findChildren<QWidget*>())
    if(auto* grid=dynamic_cast<SwatchChipGrid*>(widget)) {
      const auto found=std::ranges::find(grid->chips(),tag.material,&SwatchChip::id);
      if(found!=grid->chips().end()) {materials=grid;material_chip=int(found-grid->chips().begin());}
    }
  require(materials && materials->isVisible(),"Materials dock must show the tag's assigned Material");
  const auto chip=materials->chipRect(material_chip).center();
  // A double-click shows the Material in Attributes; a single click only picks it.
  for(const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease,QEvent::MouseButtonDblClick,QEvent::MouseButtonRelease}) {
    QMouseEvent event(type,chip,materials->mapToGlobal(chip),Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(materials,&event);
  }
  refresh();
  require(tabs->count()==2 && tabs->tabText(0)=="Basic" && tabs->tabText(1)=="Surface","Material chip must open Basic/Surface Attributes");
  tabs->setCurrentIndex(1);refresh();
  // Every Material is a graph (shader-graph.md 4.2): Surface shows its Surface Output's inputs.
  auto* roughness_row=tabs->findChild<QWidget*>("materialSurfaceRow_shader.roughness");
  auto* roughness=roughness_row?dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(roughness_row->findChild<QDoubleSpinBox*>()):nullptr;
  require(roughness && roughness->isVisible(),"Material Surface scrub field must be reachable");
  const auto material_id=tag.material;
  const auto stored_roughness=[&](const Document& document) {
    const auto* graph=document.surface_materials.graph(material_id);
    const auto* output=graph?shader_surface_output(*graph):nullptr;
    const auto* value=output?graph_shader_value(*output,kShaderRoughness):nullptr;
    return value?std::get<double>(*value):-1.0;
  };
  const auto roughness_track=[&]() -> const AnimationTrack* {
    for(const auto& track:editor.session.document().base_animation_tracks())
      if(track.owner==material_id && track.property.ends_with("shader.roughness"))return &track;
    return nullptr;
  };
  const auto base=stored_roughness(editor.session.document());
  require(editor.timeline.set_auto_key(true).ok,"Material Surface Auto Key");
  roughness->setFocus();key(*roughness,Qt::Key_Down);QMetaObject::invokeMethod(roughness,"editingFinished");refresh();
  require(roughness_track() && stored_roughness(editor.session.document())==base,"Production Material field must key without baking base");
  require(editor.timeline.set_timeline_filter(TimelineFilter::document).ok,"Material linked timeline scope");
  auto* timeline=window.timeline_->transport();timeline->setExpanded(true);timeline->refresh();
  auto* tracks=timeline->findChild<QTreeWidget*>("timelineTrackTree");
  const auto material_track=roughness_track()->id;
  bool linked{};
  for(QTreeWidgetItemIterator it(tracks);*it;++it)
    if((*it)->data(0,Qt::UserRole).toString()==QString::fromStdString(material_track.text()) &&
        (*it)->parent() && (*it)->parent()->data(0,Qt::UserRole+1).toString()==QString::fromStdString(tag.owner.text()))linked=true;
  require(linked,"Material track must be linked under its resolved mesh user");
  require(window.grab().save(directory.filePath("material-surface.png")),"Save Material Surface evidence");
  require(editor.session.undo().ok,"Undo Material Surface key");refresh();
  theme->setCurrentIndex(theme->findData(static_cast<int>(UiTheme::Dark)));apply->click();refresh();
  const auto material_count=editor.session.document().surface_materials.all().items.size();
  menu_command(*materials,"New Material");refresh();
  require(editor.session.document().surface_materials.all().items.size()==material_count+1,"Materials context menu did not create");
  require(editor.session.undo().ok,"Undo context New Material");refresh();
  return {{"passed", true}, {"tag", QString::fromStdString(tag.id.text())},
    {"checks", QJsonArray{"tag_row", "mouse_selection", "Basic_Tag_tabs", "editable_link_Surface", "Make_Unique_undo", "Materials_context_create_undo", "Enabled_undo",
      "native_material_describe", "Alt_key", "tracked_edit_base_preserved", "tracked_reset", "retained_scrub", "live_themes_hover", "Delete_undo",
      "Materials_dock", "Basic_Surface_tabs", "Surface_scrub_Auto_Key", "Material_linked_track", "Mapping_edit_key_undo_retention"}}};
}
QJsonObject AutomationControlsSmoke::run(VectoWindow& window, const QDir& directory) {
  auto& editor = window.editor();
  require(editor.session.selection().primary.has_value(), "API rectangle is not selected");
  const auto owner = *editor.session.selection().primary;
  const auto original = editor.session.document();
  const auto initial_history = editor.session.undo_size();
  window.workspace_.animation_mode = true;
  window.workspace_.timeline_expanded = true;
  window.resize(1600, 1000); window.raise(); window.activateWindow();
  const auto refresh = [&] { window.canvas().submit_scene(); window.sync_panels({}); settle(); };
  const auto seek = [&](int frame) { require(editor.timeline.set_current_frame(frame).ok, "Seek UI test frame"); refresh(); };
  const auto restore = [&] {
    if (auto* focused = QApplication::focusWidget()) focused->clearFocus();
    require(!editor.session.transaction_active(), "Field left an active transaction");
    while (editor.session.undo_size() > initial_history) require(editor.session.undo().ok, "Restore UI scenario history");
    require(editor.session.document() == original, "UI history failed to restore exact authored intent");
    require(editor.timeline.set_auto_key(false).ok, "Disable setup Auto Key");
    seek(0);
  };
  seek(0);
  window.attributes_panel_->tabs()->setCurrentWidget(window.attributes_panel_->object_attributes()); refresh();
  auto* width = window.findChild<QDoubleSpinBox*>(QStringLiteral("Object_") + QString::fromUtf8(kPrimitiveWidth.data()));
  auto* height = window.findChild<QDoubleSpinBox*>(QStringLiteral("Object_") + QString::fromUtf8(kPrimitiveHeight.data()));
  require(width && height, "Missing Object-tab size controls");
  accessible(*width); accessible(*height);
  click(*width, Qt::AltModifier);
  keyed(editor.session.document(), owner, kPrimitiveWidth, 0, 120);
  seek(10);
  require(width->accessibleDescription().contains("no key on current frame"), "Missing between-key feedback");
  const auto before_edit = editor.session.document();
  const auto history = editor.session.undo_size();
  edit(*width, 160);
  keyed(editor.session.document(), owner, kPrimitiveWidth, 10, 160);
  require(base(editor.session.document(), owner, kPrimitiveWidth) == 120 &&
          editor.session.undo_size() == history + 1, "Object size edit baked base or split history");
  const auto edited = editor.session.document();
  window.canvas().setFocus(); key(window.canvas(), Qt::Key_Z, Qt::ControlModifier); settle();
  require(editor.session.document() == before_edit, "Desktop keyboard Undo failed");
  key(window.canvas(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier); settle();
  require(editor.session.document() == edited, "Desktop keyboard Redo failed");
  menu_command(*width, QStringLiteral("Reset to Default"));
  keyed(editor.session.document(), owner, kPrimitiveWidth, 10, 320);
  require(base(editor.session.document(), owner, kPrimitiveWidth) == 120, "Reset baked the animated base");
  window.attributes_panel_->tabs()->setCurrentWidget(window.attributes_panel_->object_attributes()); refresh();
  auto* object_width = window.findChild<QDoubleSpinBox*>(QStringLiteral("Object_") + QString::fromUtf8(kPrimitiveWidth.data()));
  auto* object_height = window.findChild<QDoubleSpinBox*>(QStringLiteral("Object_") + QString::fromUtf8(kPrimitiveHeight.data()));
  require(object_width && object_height, "Missing Object-tab size fields");
  accessible(*object_width); accessible(*object_height);
  require(object_width->value() == 320 && object_height->value() == 80, "Object-tab sampled size did not refresh");
  edit(*object_width, 180);
  keyed(editor.session.document(), owner, kPrimitiveWidth, 10, 180);
  menu_command(*object_height, QStringLiteral("Set Keyframe"));
  keyed(editor.session.document(), owner, kPrimitiveHeight, 10, 80);
  restore();

  QPushButton* auto_key{};
  for (auto* button : window.findChildren<QPushButton*>()) if (button->text().contains("Auto Key")) auto_key = button;
  require(auto_key && auto_key->isVisible(), "Missing production Auto Key control");
  seek(10); auto_key->click(); settle();
  edit(*height, 95);
  keyed(editor.session.document(), owner, kPrimitiveHeight, 10, 95);
  require(base(editor.session.document(), owner, kPrimitiveHeight) == 80, "Auto Key baked height base");
  auto_key->click(); restore();

  auto* transform = window.attributes_panel_->transform_attributes();
  auto* tabs = window.attributes_panel_->tabs();
  tabs->setCurrentWidget(transform); refresh();
  auto* x = transform->findChild<QDoubleSpinBox*>(QString::fromUtf8(kTransformPositionX.data()));
  auto* y = transform->findChild<QDoubleSpinBox*>(QString::fromUtf8(kTransformPositionY.data()));
  require(x && y, "Missing Transform position controls");
  accessible(*x); accessible(*y);
  seek(10);
  require(x->value() == 60 && y->value() == 45, "Transform did not display the API-created midpoint");
  edit(*x, 75);
  keyed(editor.session.document(), owner, kTransformPositionX, 10, 75);
  require(base(editor.session.document(), owner, kTransformPositionX) == 0 &&
          track(editor.session.document(), owner, kTransformPositionY) == track(original, owner, kTransformPositionY),
          "Ordinary tracked position edit baked base or companion");
  menu_command(*y, QStringLiteral("Disable Track"));
  const auto disabled = track(editor.session.document(), owner, kTransformPositionY);
  require(!disabled.enabled && y->accessibleDescription().contains("disabled"), "Missing disabled-track feedback");
  edit(*y, 23);
  require(base(editor.session.document(), owner, kTransformPositionY) == 23 &&
          track(editor.session.document(), owner, kTransformPositionY) == disabled, "Disabled track edit changed keys");
  restore();

  auto* fill = window.quick_fields_->fill();
  accessible(*fill);
  menu_command(fill->colorAnchor(), QStringLiteral("Set Keyframe"));
  require(track(editor.session.document(), owner, kBaseFillColor).keys.size() == 1, "Fill field did not create color key");
  seek(20);
  click(fill->colorAnchor());
  auto* picker = window.quick_fields_->color_picker();
  require(picker->isVisible(), "Fill picker did not open");
  QDoubleSpinBox* red{};
  for (auto* numeric : picker->findChildren<QDoubleSpinBox*>()) if (numeric->accessibleName() == "Red") red = numeric;
  auto* accept = picker->findChild<QPushButton*>(QStringLiteral("ColorPickerAccept"));
  require(red && accept, "Missing production color editor");
  edit(*red, 220); accept->click(); settle();
  require(track(editor.session.document(), owner, kBaseFillColor).keys.size() == 2 &&
          animation_base_value(editor.session.document(), owner, kBaseFillColor) == animation_base_value(original, owner, kBaseFillColor),
          "Tracked Fill edit failed or baked authored color");
  restore();

  require(editor.creation.create_circle().ok, "Create heterogeneous multi-edit companion");
  const auto companion = *editor.session.selection().primary;
  require(editor.properties.set_properties({{std::string(kTransformPositionX), 200.0}}).ok &&
          editor.session.set_selection({owner, companion}, owner).ok, "Select mixed primitive types");
  seek(10); tabs->setCurrentWidget(transform); refresh();
  require(x->accessibleDescription().contains("mixed animation states"), "Mixed selection lacks animation feedback");
  auto_key->click(); settle();
  const auto multi_history = editor.session.undo_size();
  edit(*x, 85);
  keyed(editor.session.document(), owner, kTransformPositionX, 10, 85);
  keyed(editor.session.document(), companion, kTransformPositionX, 10, 85);
  require(base(editor.session.document(), owner, kTransformPositionX) == 0 &&
          base(editor.session.document(), companion, kTransformPositionX) == 200 &&
          editor.session.undo_size() == multi_history + 1, "Multi-edit baked bases or split history");
  auto_key->click(); restore();

  QJsonArray themes;
  seek(10);
  const auto artwork = editor.session.document();
  const auto swatch = fill->color();
  for (auto* bar : window.findChildren<QTabBar*>())
    for (int tab = 0; tab < bar->count(); ++tab)
      if (bar->tabText(tab) == QStringLiteral("Attributes")) bar->setCurrentIndex(tab);
  window.attributes_panel_->tabs()->setCurrentWidget(window.attributes_panel_->transform_attributes());
  settle();
  require(x->isVisible() && y->isVisible(), "Transform inspector is hidden in theme evidence");
  SettingsWindow settings(&window); settings.show(); settle();
  auto* sections = settings.findChild<QListWidget*>(QStringLiteral("SettingsSections"));
  require(sections, "Missing Settings navigation");
  sections->setCurrentRow(1); settle();
  auto* theme = settings.findChild<QComboBox*>(QStringLiteral("InterfaceTheme"));
  auto* apply = settings.findChild<QPushButton*>(QStringLiteral("ApplyTheme"));
  require(theme && apply, "Missing live theme controls");
  for (const auto selected : {UiTheme::Light, UiTheme::Midnight, UiTheme::Ocean, UiTheme::Orchid,
                              UiTheme::Sky, UiTheme::Slate, UiTheme::NeutralDark, UiTheme::Dark}) {
    theme->setCurrentIndex(theme->findData(static_cast<int>(selected))); apply->click(); settle();
    require(ui_theme() == selected && !apply->isEnabled(),
        qPrintable(QString("Live theme Apply failed: requested %1, actual %2")
            .arg(static_cast<int>(selected)).arg(static_cast<int>(ui_theme()))));
    require(editor.session.document() == artwork && fill->color() == swatch, "Theme changed artwork colors");
    accessible(*width); accessible(*height); accessible(*x); accessible(*y); accessible(*fill);
    settings.hide(); settle(250);
    const auto file = QStringLiteral("theme-%1.png").arg(static_cast<int>(selected));
    // Explicit diagnostic readback, separate from interactive rendering. Screen
    // grabs can be black under the host compositor; retain widgets and GPU pixels.
    window.canvas().enable_diagnostic_capture(true);
    window.canvas().submit_scene();
    const auto frame = window.canvas().consume_diagnostic_frame();
    window.canvas().enable_diagnostic_capture(false);
    require(frame.has_value(), "Missing themed production GPU diagnostic frame");
    const QImage canvas(frame->bgra_pixels.data(), static_cast<int>(frame->width),
        static_cast<int>(frame->height), static_cast<int>(frame->width * 4U), QImage::Format_ARGB32_Premultiplied);
    const auto canvas_file = QStringLiteral("theme-%1-canvas.png").arg(static_cast<int>(selected));
    require(canvas.save(directory.filePath(canvas_file)), "Cannot capture themed canvas");
    auto widgets = window.grab().toImage();
    bool varied = false;
    for (int row = 0; row < widgets.height(); row += 16)
      for (int column = 0; column < widgets.width(); column += 16)
        varied = varied || widgets.pixel(column, row) != widgets.pixel(0, 0);
    require(varied, "Blank themed widget capture");
    // Qt cannot paint the native GPU child into QWidget::grab. Compose its
    // diagnostic frame at the real child bounds and identify this derivation.
    QPainter painter(&widgets);
    painter.drawImage(QRect(window.canvas().mapTo(&window, QPoint{}), window.canvas().size()), canvas);
    painter.end();
    require(widgets.save(directory.filePath(file)), "Cannot save themed diagnostic composition");
    themes.append(QJsonObject{{"theme", static_cast<int>(selected)}, {"capture", file},
        {"capture_kind", "widget_and_gpu_diagnostic_composite"}, {"canvas_capture", canvas_file}});
    settings.show(); settle();
  }
  settings.hide(); restore();
  return {{"passed", true}, {"themes", themes}, {"owner", QString::fromStdString(owner.text())},
          {"checks", QJsonArray{"manual_key", "ordinary_tracked_edit", "auto_key", "disabled_track_base_edit",
                               "reset", "object_tab_fields", "heterogeneous_multi_edit", "keyboard_undo_redo",
                               "fill_picker", "accessibility", "live_themes"}}};
}
}  // namespace vecto_desktop
