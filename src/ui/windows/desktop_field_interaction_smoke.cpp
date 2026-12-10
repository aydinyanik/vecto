#include "desktop_field_interaction_smoke.hpp"
#include "desktop_window.hpp"
#include "attribute_help.hpp"
#include "blob_knife_tool_flyout.hpp"
#include "attribute_tooltips.hpp"
#include "hotkey_preferences.hpp"
#include "../tablet_input.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <QtGui/QHelpEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QToolTip>

namespace vecto_desktop {
namespace {

// The harness schedules finish_smoke() as a timer next to this smoke. When
// startup is slow both timers are overdue, and any nested event loop or
// processEvents() here runs finish_smoke() (its canvas drags and text edits,
// then QApplication::exit) in the middle of this smoke. Deliver only posted
// events: queued invocations such as the deferred help tooltip, update
// requests and zero timers, never the pending finish timer.
void deliver_posted_events() {
  QCoreApplication::sendPostedEvents(nullptr, 0);
}

QString widget_chain(const QWidget* widget) {
  QStringList names;
  for (auto* current = widget; current && names.size() < 5; current = current->parentWidget()) {
    const auto name = current->objectName();
    names << (name.isEmpty() ? QString::fromLatin1(current->metaObject()->className()) : name);
  }
  return names.join(QStringLiteral(" < "));
}

void print_rect(const char* label, const QRect& rect) {
  std::fprintf(stderr, " %s=%d,%d %dx%d", label, rect.x(), rect.y(), rect.width(), rect.height());
}

// Prints every ancestor of a control that hides it: a hidden widget, or a
// stacked page that is not the current one (tab pages and the Object tab's
// per-kind pages are both stacks).
void print_visibility_chain(const char* step, const char* id, const QWidget* control) {
  std::fprintf(stderr, "field smoke visibility: step=%s field=%s visible=%d hidden_by=", step, id,
               control->isVisible());
  int reported = 0;
  for (auto* current = control; current; current = current->parentWidget()) {
    const auto* stack = qobject_cast<const QStackedWidget*>(current->parentWidget());
    const bool other_page = stack && stack->currentWidget() != current;
    if (!current->isHidden() && !other_page) continue;
    const auto name = current->objectName().isEmpty()
        ? QString::fromLatin1(current->metaObject()->className()) : current->objectName();
    std::fprintf(stderr, "%s\"%s\"%s", reported++ ? " < " : "", qPrintable(name),
                 current->isHidden() ? "[hidden]" : "");
    if (other_page) {
      const auto* shown = stack->currentWidget();
      const auto shown_name = !shown ? QStringLiteral("none")
          : shown->objectName().isEmpty() ? QString::fromLatin1(shown->metaObject()->className())
          : shown->objectName();
      std::fprintf(stderr, "[page, current=\"%s\"]", qPrintable(shown_name));
    }
  }
  std::fprintf(stderr, "%s chain=\"%s\"\n", reported ? "" : "none",
               qPrintable(widget_chain(control)));
}

// Sends one real help event to the production control and reports the actual
// state when the shared help tooltip does not appear.
bool hover_shows_help(VectoWindow& window, QWidget* control, const QString& help_id,
                      const char* id, const char* phase) {
  QToolTip::hideText();
  const QPoint local = control->rect().center();
  const QPoint global = control->mapToGlobal(local);
  QHelpEvent event(QEvent::ToolTip, local, global);
  QApplication::sendEvent(control, &event);
  // The help filter defers QToolTip::showText through a queued call.
  deliver_posted_events();
  const auto description = attribute_tooltip(help_id);
  const auto shown_text = QToolTip::isVisible() ? QToolTip::text() : QString{};
  const bool marked = shown_text.contains(QStringLiteral("<!--vecto-attribute-help-->"));
  const bool described = !description.isEmpty() && shown_text.contains(description.toHtmlEscaped());
  const bool passed = !description.isEmpty() && QToolTip::isVisible() && marked && described;
  QToolTip::hideText();
  if (passed) return true;
  std::fprintf(stderr,
               "Tool help hover failed: %s phase=%s help_id=%s description=%d tooltip_visible=%d "
               "marked=%d described=%d visible=%d visible_to_window=%d enabled=%d window_active=%d "
               "pointer_buttons=%d help_paused=%d",
               id, phase, qPrintable(help_id), !description.isEmpty(), QToolTip::isVisible(),
               marked, described, control->isVisible(), control->isVisibleTo(&window),
               control->isEnabled(), window.isActiveWindow(),
               vecto::ui::TabletInput::buttons().toInt(),
               control->property(attribute_help_paused_key).toBool());
  print_rect("geometry", control->geometry());
  print_rect("global", QRect(control->mapToGlobal(QPoint{}), control->size()));
  std::fprintf(stderr, " chain=\"%s\" tooltip_head=\"%s\" plain_tooltip=\"%s\"\n",
               qPrintable(widget_chain(control)), qPrintable(shown_text.left(120)),
               qPrintable(control->toolTip().left(80)));
  return false;
}

bool tool_help_hovers(VectoWindow& window) {
  bool all_passed = true;
  // Exercise the real toolbar after shortcut observers have run, not a stand-in
  // button that never goes through the setup which used to discard descriptions.
  for (const auto* id : {"FillTool", "ConvertMenuButton", "BlobKnifeTool", "TextTool", "RailSwatchPalette",
                         "CreateMaskButton", "BooleanMenuButton", "AlignmentButton", "AlignmentMenuButton",
                         "TransformButton", "TransformMenuButton", "PivotButton", "PivotMenuButton"}) {
    auto* control = window.findChild<QWidget*>(QString::fromLatin1(id));
    if (!control) {
      std::fprintf(stderr, "Tool help hover failed: %s missing\n", id);
      all_passed = false;
      continue;
    }
    auto* flyout = dynamic_cast<FlyoutToolButton*>(control);
    const auto help_id = [&] {
      return flyout && flyout->defaultAction()
          ? flyout->defaultAction()->objectName()
          : QString::fromLatin1(id);
    };
    bool passed = hover_shows_help(window, control, help_id(), id, "initial");
    if (QString::fromLatin1(id) == QStringLiteral("FillTool")) {
      const bool presets_applied = hotkeys().apply_presets(hotkeys().presets()).isEmpty();
      passed &= presets_applied;
      passed &= hover_shows_help(window, control, help_id(), id, "after-presets");
      const auto shortcut = hotkeys().binding(QString::fromLatin1(id));
      const bool shortcut_shown = shortcut.empty() ||
          attribute_help_tooltip(control).contains(shortcut.text().toHtmlEscaped());
      passed &= shortcut_shown;
      if (!presets_applied || !shortcut_shown) {
        std::fprintf(stderr, "Tool help hover failed: %s presets_applied=%d shortcut=\"%s\" shortcut_shown=%d\n",
                     id, presets_applied, qPrintable(shortcut.text()), shortcut_shown);
      }
    }
    if (auto* blob = dynamic_cast<BlobKnifeToolFlyout*>(control)) {
      const auto original = blob->defaultAction();
      blob->setActiveTools(false, true, false);
      passed &= hover_shows_help(window, control, help_id(), id, "knife");
      blob->setActiveTools(false, false, true);
      passed &= hover_shows_help(window, control, help_id(), id, "twirl");
      const bool presets_applied = hotkeys().apply_presets(hotkeys().presets()).isEmpty();
      passed &= presets_applied;
      passed &= hover_shows_help(window, control, help_id(), id, "twirl-after-presets");
      if (!presets_applied) std::fprintf(stderr, "Tool help hover failed: %s presets_applied=0\n", id);
      blob->setActiveTools(original == blob->blobBrushAction(), original == blob->knifeAction(),
                           original == blob->twirlAction());
      blob->setActiveTools(false, false, false);
    }
    all_passed &= passed;
  }
  return all_passed;
}

}  // namespace

bool FieldInteractionSmoke::run(VectoWindow& window) {
  // The harness window opens at 1920x1080 (1200x820 with --reduced-viewport),
  // evaluate_layout() collapses the right dock below 1280 px, and the default
  // workspace shows the Object Manager tab instead of Attributes.
  // Widen the window and open the Attributes dock as a user would, and put
  // the harness layout back on every return for the smokes that follow.
  // Windows may place the harness window partly past the screen edge; pointer
  // positions mapped to an off-screen point can resolve against another
  // screen's scale, so keep the window on its screen while the smoke runs.
  // The Move tool's widget mode, which the parameter handle steps change, is
  // restored with the rest.
  // A local class has the enclosing friend function's access to the window.
  struct AttributesDockScope {
    VectoWindow& window;
    QPoint position = window.pos();
    QSize size = window.size();
    vecto::application::WorkspaceState workspace = window.workspace_;
    vecto::core::CanvasWidgetMode widget_mode = window.editor_.tools.widget_mode();

    explicit AttributesDockScope(VectoWindow& target) : window(target) {
      constexpr int expanded_width = 1440;
      constexpr int expanded_height = 900;
      window.resize(std::max(window.width(), expanded_width),
                    std::max(window.height(), expanded_height));
      if (const auto* screen = window.screen()) {
        const QRect available = screen->availableGeometry();
        if (!available.contains(window.frameGeometry())) window.move(available.topLeft());
      }
      show_attributes();
    }

    // Commits re-sync the window, so steps call this again before each gesture.
    void show_attributes() const {
      window.workspace_.right_dock_collapsed = false;
      window.workspace_.active_panel = vecto::application::Panel::attributes;
      window.workspace_.object_manager_tab_active = false;
      window.apply_layout();
      window.dock_chrome_->right_dock()->show();
      window.attributes_panel_->show();
      window.dock_chrome_->right_dock()->raise();
      // If the window still ends up narrower than 1280 px, the layout forces
      // the right docks collapsed and hides the Attributes dock. Lift the
      // collapse for the smoke without floating the dock (which activatePanel()
      // does while collapsed); the destructor's apply_layout() collapses it again.
      window.workspace_docks_->setRightCollapsed(false);
      if (auto* attributes = window.workspace_docks_->panel(QStringLiteral("attributes"))) {
        attributes->show();
        attributes->raise();
      }
      deliver_posted_events();
    }

    ~AttributesDockScope() {
      window.editor_.tools.set_canvas_widget_mode(widget_mode);
      window.workspace_ = workspace;
      window.resize(size);
      window.move(position);
      window.apply_layout();
      window.canvas_->update_overlays();
      deliver_posted_events();
    }
  };
  const AttributesDockScope dock_scope(window);

  // The primitive Width/Height/Corner Radius fields live on the Object tab's
  // generic object page. sync_panels() refreshes only the current tab's
  // pages, so select the tab first and then sync the rectangle's panel.
  auto* tabs = window.attributes_panel_->tabs();
  auto* object_page = window.attributes_panel_->object_attributes();
  tabs->setCurrentWidget(object_page);
  window.sync_panels({});
  if (tabs->currentWidget() != object_page) {
    tabs->setCurrentWidget(object_page);
    window.sync_panels({});
  }
  deliver_posted_events();

  // ObjectPropertiesControls keeps one hidden panel per cached schema, each
  // with its own Object_* fields. Edit the active panel's field, the one shown
  // on the current object page, not whichever cached panel findChild() meets
  // first: hidden panels are never refreshed.
  const auto object_field = [&window, object_page](std::string_view id) {
    const auto name = QStringLiteral("Object_") + QString::fromUtf8(id.data(), qsizetype(id.size()));
    const auto candidates = object_page->findChildren<QDoubleSpinBox*>(name);
    for (auto* candidate : candidates) {
      if (candidate->isVisibleTo(object_page)) return QPointer<QDoubleSpinBox>(candidate);
    }
    return QPointer<QDoubleSpinBox>(window.findChild<QDoubleSpinBox*>(name));
  };
  const auto object_panel_type = [](const QWidget* field) {
    for (auto* current = field; current; current = current->parentWidget()) {
      const auto type = current->property("objectPanelType");
      if (type.isValid()) return type.toString();
    }
    return QStringLiteral("none");
  };
  auto width_field = object_field(vecto::core::kPrimitiveWidth);
  auto height_field = object_field(vecto::core::kPrimitiveHeight);
  auto radius_field = object_field(vecto::core::kPrimitiveCornerRadius);
  // A commit re-syncs the panels and the window layout, which can hide the
  // instance found earlier (another cached panel, page or dock state). Before
  // each gesture, show the Object tab again and edit the fields shown now.
  const auto show_object_fields = [&](const char* step) {
    dock_scope.show_attributes();
    tabs->setCurrentWidget(object_page);
    window.sync_panels({});
    deliver_posted_events();
    width_field = object_field(vecto::core::kPrimitiveWidth);
    height_field = object_field(vecto::core::kPrimitiveHeight);
    radius_field = object_field(vecto::core::kPrimitiveCornerRadius);
    const std::pair<const char*, QDoubleSpinBox*> fields[]{
        {"width", width_field}, {"height", height_field}, {"radius", radius_field}};
    for (const auto& [id, field] : fields) {
      if (field && !field->isVisible()) print_visibility_chain(step, id, field);
    }
    return width_field && height_field && radius_field;
  };
  const auto primitive_count = window.editor_.session.document().primitives().size();
  if (!width_field || !height_field || !radius_field) {
    std::fprintf(stderr,
                 "field smoke failed: missing Object fields width=%d height=%d radius=%d primitives=%zu selected=%zu\n",
                 !width_field.isNull(), !height_field.isNull(), !radius_field.isNull(),
                 primitive_count, window.editor_.session.selection().ordered.size());
    QApplication::exit(1);
    return false;
  }
  if (!width_field->isVisible() || !radius_field->isVisible()) {
    const auto layout = vecto::application::evaluate_layout(
        window.width(), window.height(), window.workspace_);
    std::fprintf(stderr,
                 "field smoke layout detail: window=%dx%d forced_right_collapse=%d right_dock_collapsed=%d "
                 "right_dock_visible=%d attributes_visible=%d tab=\"%s\" object_page_current=%d "
                 "width_panel=\"%s\" radius_panel=\"%s\" radius_visible_to_page=%d\n",
                 window.width(), window.height(), layout.forced_right_collapse,
                 window.workspace_.right_dock_collapsed,
                 window.dock_chrome_->right_dock()->isVisible(),
                 window.attributes_panel_->isVisible(),
                 qPrintable(tabs->tabText(tabs->currentIndex())),
                 tabs->currentWidget() == object_page,
                 qPrintable(object_panel_type(width_field)),
                 qPrintable(object_panel_type(radius_field)),
                 radius_field->isVisibleTo(object_page));
    print_visibility_chain("initial", "width", width_field);
    print_visibility_chain("initial", "radius", radius_field);
  }
  const auto undo_start = window.editor_.session.undo_size();
  bool passed = primitive_count == 1;
  if (!passed) std::fprintf(stderr, "field smoke failed: primitives=%zu (expected 1)\n", primitive_count);
  passed &= tool_help_hovers(window);

  using Numeric = vecto::ui::ScrubbableDoubleSpinBox;
  const auto distance = &Numeric::directionalScrubDistance;
  const auto scrub_value = [](double initial, QPointF delta,
                              Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    return Numeric::linearScrubValue(
        initial, Numeric::directionalScrubDistance(delta), modifiers, 0.01);
  };
  const auto approximately_equal = [](double left, double right) {
    return std::abs(left - right) < 1e-9;
  };
  const double ordinary = scrub_value(10.0, {80.0, 0.0});
  const double zero_ordinary = scrub_value(0.0, {80.0, 0.0});
  const double shifted = scrub_value(10.0, {80.0, 0.0}, Qt::ShiftModifier);
  const double slowed = scrub_value(10.0, {80.0, 0.0}, Qt::AltModifier);
  const double crosses_zero = scrub_value(0.001, {0.0, 80.0}, Qt::ShiftModifier);
  const double normal_snap = scrub_value(10.3, {80.0, 0.0}, Qt::ControlModifier);
  const double shifted_snap = scrub_value(
      10.3, {80.0, 0.0}, Qt::ControlModifier | Qt::ShiftModifier);
  const double fine_snap = scrub_value(
      0.1, {80.0, 0.0}, Qt::ControlModifier | Qt::AltModifier);
  vecto::ui::NumericField reset_probe(QStringLiteral("Probe"), 2.5, &window);
  reset_probe.editor()->setValue(9.0);
  // Keep the unlaid-out probe off the window's 5 px resize edges: a press there
  // starts a manual window resize on Windows whose grab outlives this check.
  reset_probe.move(48, 48);
  // A double-click on the label resets the field. Give the event the global
  // position a real pointer would carry: the field tests it against its
  // trailing buttons before handling the double-click.
  auto* reset_line = reset_probe.editor()->findChild<QLineEdit*>(
      QString{}, Qt::FindDirectChildrenOnly);
  const QPoint reset_local(2, reset_line ? reset_line->height() / 2 : 2);
  const QPoint reset_global = reset_line ? reset_line->mapToGlobal(reset_local) : reset_local;
  QMouseEvent reset_event(QEvent::MouseButtonDblClick, QPointF(reset_local),
                          QPointF(reset_global), Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
  if (reset_line) QApplication::sendEvent(reset_line, &reset_event);
  vecto::core::Editor generate_probe_editor;
  const bool generate_probe_created = generate_probe_editor.creation.create_generate(
      vecto::core::GenerateModifierKind::path_offset,
      vecto::core::CreationMode::normal).ok;
  int generate_commits = 0;
  int generate_previews = 0;
  QString generate_failure;
  GenerateControls generate_probe(generate_probe_editor,
      [&generate_commits] { ++generate_commits; },
      [&generate_previews] { ++generate_previews; },
      [&generate_failure](QString error) { generate_failure = std::move(error); });
  generate_probe.refresh();
  const auto generate_numeric = generate_probe.findChildren<QDoubleSpinBox*>();
  auto* generate_distance = generate_probe.findChild<QDoubleSpinBox*>(
      QStringLiteral("Generate_generate.distance"));
  if (generate_distance) generate_distance->setValue(12.0);
  const auto* streamed_generate = generate_probe_editor.session.selection().primary
      ? generate_probe_editor.session.document().find_generate_modifier(
            *generate_probe_editor.session.selection().primary) : nullptr;
  const bool generate_live_preview = streamed_generate &&
      streamed_generate->distance == 12.0 && generate_probe_editor.session.transaction_active() &&
      generate_previews > 0 && generate_commits == 0 && generate_failure.isEmpty();
  if (generate_distance) {
    QMetaObject::invokeMethod(generate_distance, "editingFinished", Qt::DirectConnection);
  }
  const bool generate_single_commit = !generate_probe_editor.session.transaction_active() &&
      generate_commits == 1 && generate_failure.isEmpty();
  // The Deformer page builds its controls in idle stages, and this smoke never
  // runs timers. refresh() is the page's on-demand path that builds the rest.
  auto* bend_controls = window.attributes_panel_->bend_attributes();
  bend_controls->refresh();
  const auto bend_numeric = bend_controls->findChildren<QDoubleSpinBox*>();
  const auto scrub_fields = [](const QList<QDoubleSpinBox*>& fields) {
    return !fields.empty() && std::ranges::all_of(fields, [](const auto* field) {
      return field->property("scrubbableNumeric").toBool() &&
          dynamic_cast<const vecto::ui::NumericField*>(field->parentWidget()) != nullptr;
    });
  };
  vecto::core::Editor connect_probe_editor;
  const bool connect_probe_created = connect_probe_editor.creation.create_generate(
      vecto::core::GenerateModifierKind::connect_nearest,
      vecto::core::CreationMode::normal).ok;
  GenerateControls connect_probe(connect_probe_editor, [] {}, [] {},
                                 [](QString) {});
  connect_probe.refresh();
  const auto connect_numeric = connect_probe.findChildren<QDoubleSpinBox*>();
  const bool connect_controls_passed = connect_probe_created &&
      connect_numeric.size() == 2 && scrub_fields(connect_numeric) &&
      connect_probe.findChild<QDoubleSpinBox*>(
          QStringLiteral("Generate_connect.maximum_distance")) &&
      connect_probe.findChild<QDoubleSpinBox*>(
          QStringLiteral("Generate_connect.links"));
  FillSettingsControls sdf_probe({}, &window);
  vecto::core::AppearanceEntry sdf_entry;
  sdf_entry.kind = vecto::core::AppearanceEntryKind::fill;
  sdf_entry.material.type = vecto::core::FillMaterialType::sdf_gradient;
  sdf_entry.material.type_discriminator = "sdf_gradient";
  sdf_probe.setEntry(&sdf_entry);
  auto* sdf_distance = sdf_probe.findChild<QDoubleSpinBox*>(
      QStringLiteral("FillSdfDistance"));
  auto* sdf_mapping = sdf_probe.findChild<QComboBox*>(
      QStringLiteral("FillMappingSpace"));
  auto* sdf_spread = sdf_probe.findChild<QComboBox*>(
      QStringLiteral("FillGradientSpread"));
  auto* sdf_source = sdf_probe.findChild<QWidget*>(
      QStringLiteral("SdfObjectReferencePicker"));
  QMimeData sdf_reference_mime;
  sdf_reference_mime.setData(kObjectReferenceMime,
      QByteArray("0198f3a0-0000-7000-8000-000000000099"));
  const auto parsed_sdf_reference = object_reference_from_mime(&sdf_reference_mime);
  const bool sdf_controls_passed = sdf_distance && sdf_mapping && sdf_spread &&
      sdf_source && parsed_sdf_reference &&
      parsed_sdf_reference->text() == "0198f3a0-0000-7000-8000-000000000099" &&
      sdf_distance->property("scrubbableNumeric").toBool() &&
      !sdf_distance->isHidden() && !sdf_source->isHidden() &&
      sdf_mapping->isHidden() && !sdf_spread->isHidden();
  const bool modifier_numeric_passed = generate_probe_created &&
      scrub_fields(generate_numeric) && scrub_fields(bend_numeric) &&
      generate_live_preview && generate_single_commit &&
      connect_controls_passed && sdf_controls_passed;
  const bool numeric_widget_passed = modifier_numeric_passed &&
      distance({80.0, 0.0}) > 0.0 && distance({0.0, -80.0}) > 0.0 &&
      distance({-80.0, 0.0}) < 0.0 && distance({0.0, 80.0}) < 0.0 &&
      ordinary > 10.0 && approximately_equal(ordinary - 10.0, zero_ordinary) &&
      approximately_equal(shifted - 10.0, (ordinary - 10.0) * 10.0) &&
      approximately_equal(slowed - 10.0, (ordinary - 10.0) * 0.1) &&
      crosses_zero < 0.0 &&
      approximately_equal(normal_snap / 0.01, std::round(normal_snap / 0.01)) &&
      approximately_equal(shifted_snap / 0.1, std::round(shifted_snap / 0.1)) &&
      approximately_equal(fine_snap / 0.001, std::round(fine_snap / 0.001)) &&
      reset_probe.editor()->value() == 2.5 &&
      width_field->buttonSymbols() == QAbstractSpinBox::NoButtons &&
      height_field->buttonSymbols() == QAbstractSpinBox::NoButtons &&
      radius_field->buttonSymbols() == QAbstractSpinBox::NoButtons;
  if (!modifier_numeric_passed) {
    std::fprintf(stderr,
                 "field smoke modifier detail: generate_created=%d generate_numeric=%lld generate_scrub=%d "
                 "bend_numeric=%lld bend_scrub=%d distance_field=%d live_preview=%d previews=%d commits=%d "
                 "single_commit=%d failure=\"%s\" connect_created=%d connect_numeric=%lld connect_scrub=%d "
                 "sdf_distance=%d sdf_mapping=%d sdf_spread=%d sdf_source=%d sdf_reference=%d\n",
                 generate_probe_created, static_cast<long long>(generate_numeric.size()),
                 scrub_fields(generate_numeric), static_cast<long long>(bend_numeric.size()),
                 scrub_fields(bend_numeric), generate_distance != nullptr, generate_live_preview,
                 generate_previews, generate_commits, generate_single_commit,
                 qPrintable(generate_failure), connect_probe_created,
                 static_cast<long long>(connect_numeric.size()), scrub_fields(connect_numeric),
                 sdf_distance != nullptr, sdf_mapping != nullptr, sdf_spread != nullptr,
                 sdf_source != nullptr, parsed_sdf_reference ? 1 : 0);
    for (const auto* list : {&generate_numeric, &bend_numeric, &connect_numeric}) {
      for (const auto* field : *list) {
        const bool scrubbable = field->property("scrubbableNumeric").toBool();
        const bool in_numeric_field =
            dynamic_cast<const vecto::ui::NumericField*>(field->parentWidget()) != nullptr;
        if (scrubbable && in_numeric_field) continue;
        std::fprintf(stderr, "field smoke modifier detail: non-shared numeric \"%s\" scrubbable=%d in_numeric_field=%d\n",
                     qPrintable(widget_chain(field)), scrubbable, in_numeric_field);
      }
    }
    if (sdf_distance && sdf_mapping && sdf_spread && sdf_source) {
      std::fprintf(stderr,
                   "field smoke modifier detail: sdf distance_scrub=%d distance_hidden=%d source_hidden=%d "
                   "mapping_hidden=%d spread_hidden=%d\n",
                   sdf_distance->property("scrubbableNumeric").toBool(), sdf_distance->isHidden(),
                   sdf_source->isHidden(), sdf_mapping->isHidden(), sdf_spread->isHidden());
    }
  }
  if (modifier_numeric_passed && !numeric_widget_passed) {
    std::fprintf(stderr,
                 "field smoke numeric detail: ordinary=%.6f zero=%.6f shifted=%.6f slowed=%.6f "
                 "crosses_zero=%.6f normal_snap=%.6f shifted_snap=%.6f fine_snap=%.6f reset=%.6f "
                 "buttons=%d/%d/%d\n",
                 ordinary, zero_ordinary, shifted, slowed, crosses_zero, normal_snap, shifted_snap,
                 fine_snap, reset_probe.editor()->value(),
                 width_field->buttonSymbols() == QAbstractSpinBox::NoButtons,
                 height_field->buttonSymbols() == QAbstractSpinBox::NoButtons,
                 radius_field->buttonSymbols() == QAbstractSpinBox::NoButtons);
  }
  passed &= numeric_widget_passed;

  auto& session = window.editor_.session;
  const auto selected_primitive = [&session]() -> const vecto::core::PrimitiveIntent* {
    return session.selection().primary
        ? session.document().find_primitive(*session.selection().primary)
        : nullptr;
  };
  const auto report_step = [&](const char* step, bool step_passed, std::size_t expected_undo) {
    if (step_passed) return;
    const auto* primitive = selected_primitive();
    std::fprintf(stderr,
                 "field smoke step failed: %s undo=%zu expected=%zu active=%d fields_alive=%d/%d/%d "
                 "selected_primitive=%d selected=%zu",
                 step, session.undo_size(), expected_undo, session.transaction_active(),
                 !width_field.isNull(), !height_field.isNull(), !radius_field.isNull(),
                 primitive != nullptr, session.selection().ordered.size());
    if (primitive) {
      std::fprintf(stderr, " width=%.3f height=%.3f radius=%.3f", primitive->width,
                   primitive->height, primitive->corner_radius);
    }
    if (width_field) {
      std::fprintf(stderr, " width_field=%.3f visible=%d", width_field->value(),
                   width_field->isVisible());
    }
    std::fprintf(stderr, "\n");
  };

  // The harness window is never the foreground window on Windows, so setFocus()
  // does not deliver focus events or change QApplication::focusWidget(). Send
  // each gesture to the production field itself rather than to whatever widget
  // currently holds application focus.
  if (!show_object_fields("enter")) return false;
  width_field->setValue(321.0);
  QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(width_field, &enter);
  QKeyEvent enter_release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(width_field, &enter_release);
  deliver_posted_events();
  const auto* after_enter = selected_primitive();
  const bool enter_passed = !session.transaction_active() &&
                            session.undo_size() == undo_start + 1 &&
                            after_enter && after_enter->width == 321.0;
  const auto enter_undo = session.undo_size();
  report_step("enter", enter_passed, undo_start + 1);
  passed &= enter_passed;

  if (!show_object_fields("focus-out")) return false;
  height_field->setValue(241.0);
  QFocusEvent focus_out(QEvent::FocusOut, Qt::OtherFocusReason);
  QApplication::sendEvent(height_field, &focus_out);
  deliver_posted_events();
  const auto* after_focus = selected_primitive();
  const bool focus_passed = !session.transaction_active() &&
                            session.undo_size() == undo_start + 2 &&
                            after_focus && after_focus->height == 241.0;
  const auto focus_undo = session.undo_size();
  report_step("focus-out", focus_passed, undo_start + 2);
  passed &= focus_passed;

  // A scrub is press, a move beyond the drag distance and a release on the
  // field; the release (not a bare release without a press) commits it.
  // A real pointer lands on the field's line edit. Press near its left edge:
  // the Field-target and driven buttons sit at the right end and swallow
  // presses, so the field's centre is not a scrub surface on narrow docks.
  if (!show_object_fields("scrub")) return false;
  auto* radius_line = radius_field->findChild<QLineEdit*>(QString{}, Qt::FindDirectChildrenOnly);
  if (!radius_line) {
    std::fprintf(stderr, "field smoke failed: corner radius field has no line edit\n");
    return false;
  }
  const double radius_before = radius_field->value();
  const QPoint scrub_start(12, radius_line->height() / 2);
  const QPoint scrub_end = scrub_start + QPoint(QApplication::startDragDistance() + 30, 0);
  const auto send_scrub_mouse = [radius_line](QEvent::Type type, QPoint local,
                                              Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent event(type, QPointF(local), QPointF(radius_line->mapToGlobal(local)), button,
                      held, Qt::NoModifier);
    QApplication::sendEvent(radius_line, &event);
  };
  int scrub_value_changes = 0;
  const auto scrub_counter = QObject::connect(
      radius_field, &QDoubleSpinBox::valueChanged, radius_field,
      [&scrub_value_changes](double) { ++scrub_value_changes; });
  const bool visible_at_press = radius_line->isVisible();
  send_scrub_mouse(QEvent::MouseButtonPress, scrub_start, Qt::LeftButton, Qt::LeftButton);
  const bool visible_after_press = radius_line->isVisible();
  send_scrub_mouse(QEvent::MouseMove, scrub_end, Qt::NoButton, Qt::LeftButton);
  const double scrub_moved_value = radius_field->value();
  const bool scrub_moved_active = session.transaction_active();
  send_scrub_mouse(QEvent::MouseButtonRelease, scrub_end, Qt::LeftButton, Qt::NoButton);
  QObject::disconnect(scrub_counter);
  deliver_posted_events();
  const auto* after_scrub = selected_primitive();
  const bool scrub_passed = !session.transaction_active() &&
                            session.undo_size() == undo_start + 3 && after_scrub &&
                            std::abs(after_scrub->corner_radius - radius_before) > 1.0e-6;
  const auto scrub_undo = session.undo_size();
  if (!scrub_passed && radius_field) {
    std::fprintf(stderr,
                 "field smoke scrub detail: before=%.3f field=%.3f visible=%d enabled=%d "
                 "locked=%d size=%dx%d drag_distance=%d mouse_grabber=\"%s\" value_changes=%d "
                 "moved_value=%.3f moved_active=%d panel=\"%s\"\n",
                 radius_before, radius_field->value(), radius_field->isVisible(),
                 radius_field->isEnabled(), radius_field->property("linkLocked").toBool(),
                 radius_field->width(), radius_field->height(), QApplication::startDragDistance(),
                 QWidget::mouseGrabber() ? qPrintable(widget_chain(QWidget::mouseGrabber())) : "",
                 scrub_value_changes, scrub_moved_value, scrub_moved_active,
                 qPrintable(object_panel_type(radius_field)));
    const auto layout = vecto::application::evaluate_layout(
        window.width(), window.height(), window.workspace_);
    std::fprintf(stderr,
                 "field smoke scrub layout: window=%dx%d forced_right_collapse=%d "
                 "visible_at_press=%d visible_after_press=%d\n",
                 window.width(), window.height(), layout.forced_right_collapse,
                 visible_at_press, visible_after_press);
  }
  report_step("scrub", scrub_passed, undo_start + 3);
  passed &= scrub_passed;

  if (!show_object_fields("escape")) return false;
  width_field->setValue(777.0);
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(width_field, &escape);
  deliver_posted_events();
  const auto* after_escape = selected_primitive();
  const bool escape_passed = !session.transaction_active() &&
                             session.undo_size() == undo_start + 3 &&
                             after_escape && after_escape->width == 321.0;
  report_step("escape", escape_passed, undo_start + 3);
  passed &= escape_passed;

  // Parameter handles belong to the Move tool's parameter widget mode. Set it
  // explicitly: activate_or_toggle_move_select() toggles when Move is active.
  if (!window.editor_.tools.move_select_active()) {
    (void)window.editor_.tools.activate_or_toggle_move_select();
  }
  window.editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
  window.canvas_->update_overlays();
  qsizetype parameter_count = 0;
  qsizetype visible_parameters = 0;
  for (const auto* field : window.canvas_->findChildren<QDoubleSpinBox*>(
           QString{}, Qt::FindDirectChildrenOnly)) {
    if (!field->objectName().startsWith(QStringLiteral("canvasParameter"))) continue;
    ++parameter_count;
    if (field->isVisible()) ++visible_parameters;
  }
  // ProductCanvas keeps seven floating parameter editors, hidden until edited.
  const bool parameter_passed = parameter_count == 7 && visible_parameters == 0;
  if (!parameter_passed) {
    std::fprintf(stderr, "field smoke parameter detail: canvas_parameters=%lld visible=%lld\n",
                 static_cast<long long>(parameter_count), static_cast<long long>(visible_parameters));
  }

  bool rectangle_handles_passed = session.selection().primary.has_value();
  for (std::size_t index = 0; index < 3 && rectangle_handles_passed; ++index) {
    window.canvas_->submit_scene();
    window.canvas_->update_overlays();
    deliver_posted_events();
    const auto geometry = window.canvas_->primitive_parameter_handle_geometry(index);
    const auto* before = selected_primitive();
    if (!geometry || !before) {
      std::fprintf(stderr,
                   "field smoke handle detail: index=%zu geometry=%d primitive=%d widget_mode=%d move=%d\n",
                   index, geometry.has_value(), before != nullptr,
                   static_cast<int>(window.editor_.tools.widget_mode()),
                   window.editor_.tools.move_select_active());
      rectangle_handles_passed = false;
      break;
    }
    const double before_value = index == 0 ? before->width
        : index == 1 ? before->height : before->corner_radius;
    const auto undo_before = session.undo_size();
    const QPointF start = geometry->center();
    const QPointF delta = index == 0 ? QPointF{7.0, 0.0}
        : index == 1 ? QPointF{0.0, -7.0} : QPointF{-7.0, 0.0};
    const QPointF target = start + delta;
    QMouseEvent press(QEvent::MouseButtonPress, start,
                      window.canvas_->mapToGlobal(start.toPoint()), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window.canvas_, &press);
    QMouseEvent move(QEvent::MouseMove, target,
                     window.canvas_->mapToGlobal(target.toPoint()), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window.canvas_, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, target,
                        window.canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(window.canvas_, &release);
    const auto* after = selected_primitive();
    const double after_value = !after ? before_value : index == 0 ? after->width
        : index == 1 ? after->height : after->corner_radius;
    const bool committed = after && std::abs(after_value - before_value) > 1.0e-6 &&
        session.undo_size() == undo_before + 1 && !session.transaction_active();
    const bool undo_redo = committed && session.undo().ok && session.redo().ok;
    if (!committed || !undo_redo) {
      std::fprintf(stderr,
                   "field smoke handle detail: index=%zu start=%.1f,%.1f before=%.3f after=%.3f "
                   "undo=%zu expected=%zu active=%d committed=%d undo_redo=%d\n",
                   index, start.x(), start.y(), before_value, after_value, session.undo_size(),
                   undo_before + 1, session.transaction_active(), committed, undo_redo);
    }
    rectangle_handles_passed &= committed && undo_redo;
  }
  passed &= parameter_passed && rectangle_handles_passed;
  if (!passed) {
    const auto* primitive = selected_primitive();
    std::fprintf(stderr,
                 "field smoke failed: modifier_fields=%d enter=%d/%zu focus=%d/%zu scrub=%d/%zu escape=%d "
                 "parameter=%d rectangle_handles=%d undo=%zu undo_start=%zu active=%d width=%.2f\n",
                 modifier_numeric_passed, enter_passed, enter_undo,
                 focus_passed, focus_undo, scrub_passed, scrub_undo,
                 escape_passed, parameter_passed, rectangle_handles_passed,
                 session.undo_size(), undo_start, session.transaction_active(),
                 primitive ? primitive->width : -1.0);
  }
  // finish_smoke() runs next; hand it the Object tab this smoke used to leave.
  tabs->setCurrentWidget(window.attributes_panel_->object_attributes());
  return passed;
}

}  // namespace vecto_desktop
