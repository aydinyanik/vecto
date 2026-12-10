#include "attributes_panel.hpp"
#include "../windows/material_controls.hpp"
#include "../windows/particle_section_controls.hpp"
#include "../windows/property_layout.hpp"
#include "../windows/audio_fx_controls.hpp"
#include "../windows/curve_probe_controls.hpp"
#include "../windows/custom_property_controls.hpp"
#include "../windows/node_graph_node_attributes.hpp"

#include "attributes_panel_includes.hpp"
#include "../windows/track_constraint_controls.hpp"
#include "../windows/tracking_sampling.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tabs.hpp"
#include "../windows/canvas_image_region.hpp"
#include "vecto/core/artboard_commands.hpp"

#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto_desktop {

using namespace vecto::ui::windows;

AttributesPanel::AttributesPanel(DesktopShell& shell, QWidget* parent, Links links)
    : QWidget(parent), shell_(shell), editor_(shell.editor()), links_(std::move(links)) {
  setObjectName(QStringLiteral("attributeEditorPane"));
  AnimationFieldInteraction::enableHelp(this);
  set_object_reference_canvas_picker(window(), [panel = QPointer<AttributesPanel>(this)](QPoint global) {
    return panel ? panel->canvas().object_reference_at_global(global) : std::optional<vecto::core::Uuid>{};
  });
  set_object_reference_selector(window(), [panel = QPointer<AttributesPanel>(this)](const vecto::core::Uuid& id) {
    if (panel) panel->select_referenced_object(id);
  });
  // Track targets: markers of every visible tracker are sampled on the canvas.
  set_track_reference_canvas(window(), {[panel = QPointer<AttributesPanel>(this)](QPoint global) {
    return panel ? tracking_track_at_global(panel->editor_, panel->canvas(), global) : std::optional<vecto::core::TrackRef>{};
  }, [panel = QPointer<AttributesPanel>(this)] { if (panel) panel->canvas().update_overlays(); }});
  set_canvas_image_sampler(window(), [panel = QPointer<AttributesPanel>(this)](QPoint global, int size) {
    return panel ? panel->canvas().image_region_at_global(global, size) : std::optional<CanvasImageRegion>{};
  });
  set_canvas_point_probe(window(), {[panel = QPointer<AttributesPanel>(this)](QPoint global) {
    return panel ? panel->canvas().document_point_at_global(global) : std::optional<vecto::core::Point>{};
  }, [panel = QPointer<AttributesPanel>(this)](std::optional<vecto::core::Point> at, const QString& text) {
    if (panel) panel->canvas().set_probe_label(at, text);
  }});
}

void AttributesPanel::select_referenced_object(const vecto::core::Uuid& id) {
  // Ids that name no scene object (resources, deleted targets) select nothing.
  const auto* artboard = editor_.session.document().owning_artboard(id);
  if (!artboard) return;
  vecto::core::ActionResult result{true, {}};
  if (artboard->id != editor_.session.active_artboard_id())
    result = editor_.artboards.activate_artboard(artboard->id);
  if (result.ok) result = editor_.session.set_selection(id);
  if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
  canvas().submit_scene();
  sync_panels();
}

QWidget* AttributesPanel::materials_panel() const { return materials_->panel(); }

void AttributesPanel::create_artboard_controls() {
  artboard_controls_ = new ArtboardManagerControls(
      editor_, [this] {
        if (editor_.session.transaction_active()) sync_panel_values();
        else { canvas().submit_scene(); sync_panels(); }
      },
      [this](QString error) { shell_.show_warning(error); }, this);
}

void AttributesPanel::create_pages(const std::function<void(const QString&)>& progress) {
if (progress) progress(QStringLiteral("Loading object and transform controls..."));
attributes_ = new AttributeTabs(this);
attributes_->setAccessibleName(QStringLiteral("Attribute tabs"));
setup_attribute_tab_chrome();
// Tab pages are built inside the tab widget's page stack: adding a finished,
// parentless page would restyle its whole tree.
auto* pages = tab_pages();
materials_=std::make_shared<MaterialControls>(editor_,pages,
  [this]{canvas().submit_scene();sync_panels();},
  [this]{canvas().submit_scene();sync_panel_values();},
  [this](QString error){shell_.show_warning(error);});

slice001_controls_ = new Slice001Controls(
  editor_, [this] { canvas().submit_scene(); sync_panels(); },
  [this](QString error) { shell_.show_warning(error); }, pages);
const auto custom_page = [&](bool asset, CustomPropertyControls*& controls) {
  auto* scroll = new QScrollArea(pages);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setObjectName(asset ? QStringLiteral("AssetAttributes") : QStringLiteral("CustomAttributes"));
  controls = new CustomPropertyControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, scroll, asset);
  scroll->setWidget(controls);
  // Like every page that is not a tab yet: hidden until a tab shows it.
  scroll->hide();
  return scroll;
};
custom_scroll_ = custom_page(false, custom_controls_);
asset_scroll_ = custom_page(true, asset_controls_);
if (progress) progress(QStringLiteral("Loading transform inspector..."));
transform_attributes_ = new TransformAttributesControls(
  editor_, [this] { canvas().submit_scene(); sync_panels(); },
  [this] { canvas().submit_scene(); },
  [this](QString error) { shell_.show_warning(error); }, pages);
auto* reset_coordinates = new QPushButton(QStringLiteral("Reset Coordinates"), transform_attributes_->widget());
reset_coordinates->setObjectName(QStringLiteral("TransformResetCoordinates"));
bind_attribute_help(reset_coordinates, QStringLiteral("transform.reset_coordinates"));
auto* transform_layout = qobject_cast<QVBoxLayout*>(transform_attributes_->widget()->layout());
transform_layout->insertWidget(transform_layout->count() - 1, reset_coordinates);
connect(reset_coordinates, &QPushButton::clicked, this, [this] {
  if (links_.reset_coordinates) links_.reset_coordinates();
});
if (progress) progress(QStringLiteral("Loading object properties..."));
object_properties_ = new ObjectPropertiesControls(
  editor_, [this] { canvas().submit_scene(); sync_panels(); },
  [this] { canvas().submit_scene(); },
  [this](QString error) { shell_.show_warning(error); },
  [this](vecto::core::Uuid blend) {
    canvas().activate_blend_spine_pick(std::move(blend));
  },
  [this] { links_.add_rig_chain(); });
object_properties_->pick_dimension = [this](auto ids, bool start) { canvas().activate_dimension_pick(std::move(ids), start); };
object_attributes_ = new QStackedWidget(pages);
if (progress) progress(QStringLiteral("Loading media controls..."));
#ifdef VECTO_ALEMBIC
alembic_controls_ = new AlembicControls(editor_, [this](bool activate) {
    if (activate) canvas().return_to_output_camera();
    canvas().submit_scene(); sync_panels();
  },
  [this](QString error) { shell_.show_warning(error); });
object_attributes_->addWidget(alembic_controls_);
#endif
#ifdef VECTO_LINKED_IMAGES
image_controls_ = new ImageControls(editor_,
  [this] { canvas().submit_scene(); sync_panels(); },
  [this] { canvas().submit_scene(); links_.refresh_transport(); },
  [this](QString error) { shell_.show_warning(error); });
object_attributes_->addWidget(image_controls_);
audio_fx_controls_ = new Slice005Controls(editor_,
  [this] { canvas().submit_scene(); sync_panels(); },
  [this] { canvas().submit_scene(); links_.refresh_transport(); },
  [this](QString error) { shell_.show_warning(error); }, {}, {}, pages, true, progress, true);
audio_fx_controls_->hide();
// The selected audio effects own their Field layers; the inspected object is their clip.
audio_fields_ = new AssignmentControls(editor_, AssignmentControls::Mode::fields,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); }, pages,
    [this] { canvas().submit_scene(); }, [this] {
      vecto::core::SelectionState selection;
      for (const auto& ref : editor_.images.selected_audio_fx()) if (!ref.effect.empty()) {
        if (!selection.primary) selection.primary = ref.effect;
        selection.ordered.push_back(ref.effect);
      }
      return selection;
    });
audio_fields_->setObjectName(QStringLiteral("AudioEffectFields"));
audio_fields_->hide();
curve_probes_scroll_ = new QScrollArea(pages);
curve_probes_scroll_->setFrameShape(QFrame::NoFrame);
curve_probes_scroll_->setWidgetResizable(true);
curve_probes_ = new CurveProbeControls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this] { canvas().submit_scene(); links_.refresh_transport(); },
    [this](QString error) { shell_.show_warning(error); },
    [this](QPoint global) { return canvas().constraint_target_at_global(global); }, curve_probes_scroll_);
curve_probes_scroll_->setWidget(curve_probes_);
// Not a tab yet: hidden, or its divider shows at the top of every tab.
curve_probes_scroll_->hide();
canvas().paste_image_from_clipboard = [this] { image_controls_->paste_clipboard_image(); };
#endif

if (progress) progress(QStringLiteral("Loading object effect stacks..."));
node_fx_attributes_scroll_ = new QScrollArea;
node_fx_attributes_scroll_->setWidgetResizable(true);
node_fx_attributes_scroll_->setFrameShape(QFrame::NoFrame);
node_fx_attributes_ = new NodeFxStackControls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); }, true);
node_fx_attributes_scroll_->setWidget(node_fx_attributes_);
artboard_object_page_ = new CollapsibleAttributePage(QStringLiteral("Artboard Properties"), artboard_controls_, object_attributes_);
generic_object_page_ = object_properties_;
for (auto* page : {artboard_object_page_, generic_object_page_}) object_attributes_->addWidget(page);

if (progress) progress(QStringLiteral("Loading animation and appearance controls..."));
animation_track_attributes_ = new AnimationTrackControls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this] { canvas().submit_scene(); links_.refresh_transport(); },
    [this](QString error) { shell_.show_warning(error); });
animation_layer_attributes_ = new AnimationLayerControls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this] { canvas().submit_scene(); links_.refresh_transport(); },
    [this](QString error) { shell_.show_warning(error); });
animation_clip_attributes_ = new AnimationClipControls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); });
appearance_attributes_ = new Slice005Controls(editor_,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this] { canvas().update_overlays(nullptr,false); canvas().submit_scene(); },
    [this](QString error) { shell_.show_warning(error); },
    [this](const vecto::core::AppearanceEntrySelection& selection, int spacing) {
      canvas().begin_gradient_sampling(selection, spacing);
    },
    [this](QPoint global) {
      return canvas().object_reference_at_global(global);
    }, pages, true, progress);
canvas().spectral_effect_targets = [controls = QPointer<Slice005Controls>(appearance_attributes_)](vecto::core::EffectType type) {
  return controls ? controls->selected_effects_of_type(type) : std::vector<vecto::core::EffectSelection>{};
};
if (progress) progress(QStringLiteral("Loading field assignments..."));
effector_attributes_ = new AssignmentControls(editor_, AssignmentControls::Mode::effectors,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); }, nullptr,
    [this] { canvas().submit_scene(); });
field_attributes_ = new AssignmentControls(editor_, AssignmentControls::Mode::fields,
    [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); }, nullptr,
    [this] { canvas().submit_scene(); });
}

QStackedWidget* AttributesPanel::tab_pages() const {
  return attributes_->findChild<QStackedWidget*>(QStringLiteral("qt_tabwidget_stackedwidget"),
                                                 Qt::FindDirectChildrenOnly);
}

// Pages for one object kind are built the first time that kind is inspected,
// or earlier by the idle prebuilder, directly inside their final parents.
void AttributesPanel::ensure_text_page() {
  if (text_object_page_) return;
  text_object_page_ = new CollapsibleAttributePage(QStringLiteral("Text Properties"), [this](QWidget* parent) {
    text_attributes_scroll_ = new QScrollArea(parent);
    text_attributes_scroll_->setFrameShape(QFrame::NoFrame);
    text_attributes_scroll_->setWidgetResizable(true);
    slice002_controls_ = new Slice002Controls(editor_, false,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, text_attributes_scroll_->viewport());
    slice002_controls_->setMinimumHeight(292);
    slice002_controls_->relink_font_files = relink_font_files_;
    text_attributes_scroll_->setWidget(slice002_controls_);
    return text_attributes_scroll_;
  }, object_attributes_);
  object_attributes_->addWidget(text_object_page_);
}

void AttributesPanel::set_relink_font_files(
    std::function<void(std::vector<vecto::core::ReferenceUse>, QString)> relink) {
  relink_font_files_ = std::move(relink);
  if (slice002_controls_) slice002_controls_->relink_font_files = relink_font_files_;
}

void AttributesPanel::ensure_simulation_object_page() {
  if (simulation_object_page_) return;
  simulation_object_page_ = new QScrollArea(object_attributes_);
  simulation_object_page_->setWidgetResizable(true);
  simulation_object_page_->setFrameShape(QFrame::NoFrame);
  auto* content = new QWidget(simulation_object_page_);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setAlignment(Qt::AlignTop);
  const auto changed = [this] {
    if (editor_.session.transaction_active()) sync_panel_values();
    else { canvas().submit_scene(); sync_panels(); }
  };
  const auto failed = [this](QString error) { shell_.show_warning(error); };
  const auto pick = [this](QPoint global) { return canvas().object_reference_at_global(global); };
  force_attributes_ = new PhysicsForceControls(editor_, changed, failed, content, pick);
  physics_constraint_attributes_ = new HingeControls(editor_, changed, failed, content, pick);
  layout->addWidget(force_attributes_);
  layout->addWidget(physics_constraint_attributes_);
  simulation_object_page_->setWidget(content);
  object_attributes_->addWidget(simulation_object_page_);
  AnimationFieldInteraction::enableHelp(content);
  attribute_panels_dirty_.insert(force_attributes_);
  attribute_panels_dirty_.insert(physics_constraint_attributes_);
}

void AttributesPanel::ensure_physics_page() {
  if (physics_attributes_scroll_) return;
  physics_attributes_scroll_ = new QScrollArea(tab_pages());
  physics_attributes_scroll_->hide();
  physics_attributes_scroll_->setWidgetResizable(true);
  physics_attributes_scroll_->setFrameShape(QFrame::NoFrame);
  physics_attributes_ = new PhysicsControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, physics_attributes_scroll_->viewport(),
      [this](QPoint global) { return canvas().object_reference_at_global(global); }, true);
  physics_attributes_->set_preview([this] { sync_panel_values(); });
  physics_attributes_scroll_->setWidget(physics_attributes_);
  physics_attributes_->prebuild();
  attribute_panels_dirty_.insert(physics_attributes_);
}

void AttributesPanel::ensure_solid_page() {
  if (solid_attributes_scroll_) return;
  solid_attributes_scroll_ = new QScrollArea(tab_pages());
  solid_attributes_scroll_->hide();
  solid_attributes_scroll_->setWidgetResizable(true);
  solid_attributes_scroll_->setFrameShape(QFrame::NoFrame);
  auto* solid_page = new QWidget(solid_attributes_scroll_->viewport());
  auto* solid_layout = new QVBoxLayout(solid_page);
  solid_layout->setContentsMargins(0, 0, 0, 0);
  solid_layout->setAlignment(Qt::AlignTop);
  layer_3d_attributes_ = new Layer3DControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, solid_page);
  solid_attributes_ = new SolidControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); sync_panel_values(); },
      [this](QString error) { shell_.show_warning(error); }, solid_page);
  solid_layout->addWidget(layer_3d_attributes_);
  solid_layout->addWidget(solid_attributes_);
  solid_attributes_scroll_->setWidget(solid_page);
}

// The 3D Layer's Export tab (File > Export 3D Layer settings, alembic.md 14).
void AttributesPanel::ensure_layer_3d_export_page() {
  if (layer_3d_export_scroll_) return;
  layer_3d_export_scroll_ = new QScrollArea(tab_pages());
  layer_3d_export_scroll_->setObjectName(QStringLiteral("Layer3DExportTab"));
  layer_3d_export_scroll_->hide();
  layer_3d_export_scroll_->setWidgetResizable(true);
  layer_3d_export_scroll_->setFrameShape(QFrame::NoFrame);
  layer_3d_export_attributes_ = new Layer3DExportControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, layer_3d_export_scroll_->viewport());
  layer_3d_export_scroll_->setWidget(layer_3d_export_attributes_);
}

void AttributesPanel::ensure_solid_object_page() {
  if (solid_object_page_) return;
  // No fold of its own: the controls already group their rows under titled sections.
  solid_object_page_ = new QScrollArea(object_attributes_);
  solid_object_page_->setFrameShape(QFrame::NoFrame);
  solid_object_page_->setWidgetResizable(true);
  solid_object_attributes_ = new SolidControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); sync_panel_values(); },
      [this](QString error) { shell_.show_warning(error); }, solid_object_page_->viewport());
  solid_object_attributes_->setObjectName(QStringLiteral("SolidObjectControls"));
  solid_object_page_->setWidget(solid_object_attributes_);
  object_attributes_->addWidget(solid_object_page_);
}

void AttributesPanel::ensure_bend_page() {
  if (bend_object_page_) return;
  bend_object_page_ = new CollapsibleAttributePage(QStringLiteral("Deformer Properties"), [this](QWidget* parent) {
    bend_attributes_scroll_ = new QScrollArea(parent);
    bend_attributes_scroll_->setFrameShape(QFrame::NoFrame);
    bend_attributes_scroll_->setWidgetResizable(true);
    bend_attributes_ = new Slice003Controls(editor_,
        [this] { canvas().submit_scene(); sync_panels(); },
        [this](QString error) { shell_.show_warning(error); }, bend_attributes_scroll_->viewport(),
        [this] { canvas().submit_scene(); },
        [this](QPoint global) { return canvas().object_reference_at_global(global); }, true);
    bend_attributes_->prebuild();
    bend_attributes_scroll_->setWidget(bend_attributes_);
    return bend_attributes_scroll_;
  }, object_attributes_);
  object_attributes_->addWidget(bend_object_page_);
}

void AttributesPanel::ensure_boolean_page() {
  if (boolean_object_page_) return;
  boolean_object_page_ = new CollapsibleAttributePage(QStringLiteral("Boolean Properties"), [this](QWidget* parent) {
    boolean_attributes_ = new Slice004Controls(editor_,
        [this] { canvas().submit_scene(); sync_panels(); },
        [this](QString error) { shell_.show_warning(error); }, parent);
    boolean_attributes_->setMinimumHeight(180);
    return boolean_attributes_;
  }, object_attributes_);
  object_attributes_->addWidget(boolean_object_page_);
}

void AttributesPanel::ensure_generate_page() {
  if (generate_object_page_) return;
  generate_object_page_ = new CollapsibleAttributePage(QStringLiteral("Generator Properties"), [this](QWidget* parent) {
    generate_attributes_ = new GenerateControls(editor_,
        [this] { canvas().submit_scene(); sync_panels(); },
        [this] { canvas().submit_scene(); },
        [this](QString error) { shell_.show_warning(error); }, parent);
    generate_attributes_->set_image_trace_preview_changed(
        [this](bool visible) { canvas().set_image_trace_points_visible(visible); });
    generate_attributes_->set_object_picker([this](QPoint global) { return canvas().object_reference_at_global(global); });
    return generate_attributes_;
  }, object_attributes_);
  object_attributes_->addWidget(generate_object_page_);
}

void AttributesPanel::ensure_generate_output_page() {
  if (generate_output_attributes_) return;
  generate_output_attributes_ = new GenerateControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, tab_pages());
  generate_output_attributes_->setObjectName(QStringLiteral("GenerateOutputTab"));
  generate_output_attributes_->set_output_page(true);
  generate_output_attributes_->hide();
}

void AttributesPanel::ensure_modifier_input_page() {
  if (modifier_input_scroll_) return;
  modifier_input_scroll_ = new QScrollArea(tab_pages());
  modifier_input_scroll_->setObjectName(QStringLiteral("ModifierInputTab"));
  modifier_input_scroll_->setFrameShape(QFrame::NoFrame);
  modifier_input_scroll_->setWidgetResizable(true);
  modifier_input_attributes_ = new ModifierInputControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, modifier_input_scroll_->viewport());
  modifier_input_scroll_->setWidget(modifier_input_attributes_);
  modifier_input_scroll_->hide();
  attribute_panels_dirty_.insert(modifier_input_attributes_);
}

void AttributesPanel::ensure_particle_pages() {
  if (particle_render_scroll_) return;
  using Section = ParticleSectionControls::Section;
  const std::array<std::pair<Section, QScrollArea**>, 2> pages{{
      {Section::appearance, &particle_appearance_scroll_}, {Section::render, &particle_render_scroll_}}};
  for (std::size_t i = 0; i < pages.size(); ++i) {
    auto* scroll = new QScrollArea(tab_pages());
    scroll->setObjectName(QStringLiteral("ParticleTab%1").arg(i));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* page = new QWidget(scroll->viewport());
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(2, 2, 2, 2);
    column->setAlignment(Qt::AlignTop);
    particle_pages_[i] = new ParticleSectionControls(editor_, pages[i].first,
        [this] { canvas().submit_scene(); sync_panels(); }, [this] { canvas().submit_scene(); },
        [this](QString error) { shell_.show_warning(error); }, page);
    column->addWidget(particle_pages_[i]);
    constrain_property_content(page);
    scroll->setWidget(page);
    scroll->hide();
    attribute_panels_dirty_.insert(particle_pages_[i]);
    *pages[i].second = scroll;
  }
}

// A page built after the last refresh of its controls is stale until exposed.
void AttributesPanel::ensure_tracking_page() {
  if (tracking_page_) return;
  // The Tracker page scrolls when the inspector is shorter than its controls (never clipped).
  tracking_page_ = new QScrollArea(object_attributes_);
  tracking_page_->setFrameShape(QFrame::NoFrame);
  tracking_page_->setWidgetResizable(true);
  tracking_controls_ = new MotionTrackerControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
    [this](QString error) { shell_.show_warning(error); }, tracking_page_->viewport());
  tracking_controls_->selection_changed = [this] { canvas().update_overlays(); };
  tracking_page_->setWidget(tracking_controls_);
  object_attributes_->addWidget(tracking_page_);
  attribute_panels_dirty_.insert(tracking_controls_);
}

void AttributesPanel::ensure_cloner_page() {
  if (cloner_attributes_) return;
  cloner_attributes_ = new ClonerControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, object_attributes_);
  cloner_object_page_ = cloner_attributes_;
  object_attributes_->addWidget(cloner_object_page_);
}

void AttributesPanel::ensure_automata_page() {
  if (automata_attributes_) return;
  automata_attributes_ = new GenerateControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, tab_pages());
  automata_attributes_->setObjectName(QStringLiteral("AutomataSimulation"));
  automata_attributes_->hide();
  attribute_panels_dirty_.insert(automata_attributes_);
}

void AttributesPanel::ensure_instance_page() {
  if (instance_attributes_) return;
  instance_attributes_ = new InstanceControls(
      editor_,
      [this](QPoint global) {
        return canvas().object_reference_at_global(global);
      },
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); });
  // Its own tab: the Object tab shows the master's settings through the Instance (INSTANCE-002).
  instance_object_page_ = new CollapsibleAttributePage(QStringLiteral("Instance Properties"), instance_attributes_);
}

void AttributesPanel::ensure_composition_page() {
  if (composition_attributes_) return;
  composition_attributes_ = new CompositionControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); links_.refresh_transport(); },
      [this](QString error) { shell_.show_warning(error); }, [this](const auto& id) { canvas().frame_item(id); });
  composition_object_page_ = new CollapsibleAttributePage(QStringLiteral("Artboard Instance"), composition_attributes_);
  object_attributes_->addWidget(composition_object_page_);
}

void AttributesPanel::ensure_layout_page() {
  if (layout_attributes_) return;
  layout_attributes_ = new LayoutControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); }, [this](QString message) { show_status(message); }, tab_pages());
  layout_attributes_->hide();
}

void AttributesPanel::ensure_point_generator_page() {
  if (point_generator_scroll_) return;
  point_generator_scroll_ = new QScrollArea(object_attributes_);
  point_generator_scroll_->setFrameShape(QFrame::NoFrame);
  point_generator_scroll_->setWidgetResizable(true);
  point_generator_attributes_ = new PointGeneratorControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, point_generator_scroll_->viewport());
  point_generator_attributes_->set_preview([this]{canvas().submit_scene();});
  point_generator_scroll_->setWidget(point_generator_attributes_);
  object_attributes_->addWidget(point_generator_scroll_);
}

void AttributesPanel::ensure_point_cloud_page() {
  if (point_cloud_object_page_) return;
  point_cloud_object_page_ = new CollapsibleAttributePage(QStringLiteral("Manual Point Cloud Properties"), [this](QWidget* parent) {
    point_cloud_attributes_scroll_ = new QScrollArea(parent);
    point_cloud_attributes_scroll_->setFrameShape(QFrame::NoFrame);
    point_cloud_attributes_scroll_->setWidgetResizable(true);
    point_cloud_attributes_ = new PointCloudControls(
        editor_, canvas(), [this] { canvas().submit_scene(); sync_panels(); },
        [this](QString error) { shell_.show_warning(error); }, point_cloud_attributes_scroll_->viewport());
    point_cloud_attributes_->set_preview([this] { sync_panel_values(); });
    point_cloud_attributes_scroll_->setWidget(point_cloud_attributes_);
    return point_cloud_attributes_scroll_;
  }, object_attributes_);
  object_attributes_->addWidget(point_cloud_object_page_);
}

void AttributesPanel::ensure_paint_layer_page() {
  if (paint_layer_object_page_) return;
  paint_layer_object_page_ = new CollapsibleAttributePage(QStringLiteral("Paint Layer Properties"), [this](QWidget* parent) {
    paint_layer_controls_ = new PaintLayerControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
        [this](QString error) { shell_.show_warning(error); }, parent);
    return paint_layer_controls_;
  }, object_attributes_);
  object_attributes_->addWidget(paint_layer_object_page_);
}

void AttributesPanel::ensure_effector_page() {
  if (effector_object_page_) return;
  effector_object_page_ = new CollapsibleAttributePage(QStringLiteral("Effector Properties"), [this](QWidget* parent) {
    effector_object_controls_ = new EffectorFieldPropertyControls(editor_,
        EffectorFieldPropertyControls::Mode::effector,
        [this] { canvas().submit_scene(); sync_panels(); },
        [this] { canvas().submit_scene(); },
        [this](QString error) { shell_.show_warning(error); }, parent);
    return effector_object_controls_;
  }, object_attributes_);
  object_attributes_->addWidget(effector_object_page_);
}

void AttributesPanel::ensure_field_page() {
  if (field_object_page_) return;
  field_object_page_ = new CollapsibleAttributePage(QStringLiteral("Field Properties"), [this](QWidget* parent) {
    field_object_controls_ = new EffectorFieldPropertyControls(editor_,
        EffectorFieldPropertyControls::Mode::field,
        [this] { canvas().submit_scene(); sync_panels(); },
        [this] { canvas().submit_scene(); },
        [this](QString error) { shell_.show_warning(error); }, parent);
    return field_object_controls_;
  }, object_attributes_);
  object_attributes_->addWidget(field_object_page_);
  field_remap_controls_ = new EffectorFieldPropertyControls(editor_,
      EffectorFieldPropertyControls::Mode::field,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, tab_pages(),
      EffectorFieldPropertyControls::Page::remap);
  field_remap_controls_->hide();
}

void AttributesPanel::ensure_mask_page() {
  if (mask_object_page_) return;
  mask_object_page_ = new CollapsibleAttributePage(QStringLiteral("Mask Properties"), [this](QWidget* parent) {
    mask_object_controls_ = new MaskObjectControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
        [this] { canvas().submit_scene(); }, [this](QString error) { shell_.show_warning(error); }, parent);
    return mask_object_controls_;
  }, object_attributes_);
  object_attributes_->addWidget(mask_object_page_);
}

void AttributesPanel::ensure_null_page() {
  if (null_object_page_) return;
  // No fold of its own: the controls already group their rows under titled sections.
  auto* null_scroll = new QScrollArea(object_attributes_);
  null_scroll->setFrameShape(QFrame::NoFrame);
  null_scroll->setWidgetResizable(true);
  null_object_page_ = null_scroll;
  null_object_controls_ = new NullObjectControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().submit_scene(); sync_panel_values(); }, [this](QString error) { shell_.show_warning(error); },
      null_scroll->viewport());
#ifdef VECTO_LINKED_IMAGES
  // Beauty Pass Only keeps each group's beauty pass, read from its EXR's pass list.
  null_object_controls_->set_single_pass_action([this](const std::vector<vecto::core::Uuid>& groups) {
    const auto& document = editor_.session.document();
    std::vector<std::pair<vecto::core::Uuid, std::string>> passes;
    for (const auto& id : groups) {
      const auto images = vecto::core::render_pass_group_images(document, id);
      const auto pass = images.empty() ? std::string() : vecto::ui::windows::beauty_pass_name(
          vecto::ui::windows::document_image_passes(document, *images.front()));
      if (pass.empty()) return vecto::core::ActionResult{false, "Load the render's EXR file before choosing a pass"};
      passes.emplace_back(id, pass);
    }
    return editor_.creation.use_single_render_pass(passes);
  });
  null_object_controls_->set_sequence_controls(new vecto::ui::windows::ImageSequenceControls({
      .images = [this] { return image_controls_->sequence_images(editor_.session.inspected_selection().ordered); },
      .edit = [this](std::vector<vecto::core::ImageIntent> images, std::string label) {
        image_controls_->edit_sequences(std::move(images), std::move(label));
      },
      .update = [this] { image_controls_->update_sequences(editor_.session.inspected_selection().ordered); },
      .single_frame = [this] { image_controls_->use_single_frame(editor_.session.inspected_selection().ordered); },
      .busy = [this] { return image_controls_->sequence_busy(); }}, null_object_controls_));
#endif
  null_scroll->setWidget(null_object_controls_);
  object_attributes_->addWidget(null_object_page_);
}

void AttributesPanel::ensure_character_page() {
  if (character_scroll_) return;
  character_scroll_ = new QScrollArea(tab_pages());
  character_scroll_->setObjectName(QStringLiteral("CharacterTab"));
  character_scroll_->setFrameShape(QFrame::NoFrame);
  character_scroll_->setWidgetResizable(true);
  character_page_ = new CharacterPage(editor_, [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, character_scroll_->viewport());
  character_scroll_->setWidget(character_page_);
  character_scroll_->hide();
}

void AttributesPanel::ensure_scan_page() {
  if (scan_object_page_) return;
  scan_object_page_ = new CollapsibleAttributePage(QStringLiteral("Scan Properties"), [this](QWidget* parent) {
    scan_controls_ = new ScanCleanupControls(editor_, [this] { canvas().submit_scene(); sync_panels(); },
        [this] { canvas().submit_scene(); sync_panel_values(); }, [this](QString error) { shell_.show_warning(error); },
        [this] {
          const auto& selection = editor_.session.inspected_selection().ordered;
          if (selection.size() == 1 && register_scans(editor_, selection.front(), window())) {
            canvas().submit_scene(); sync_panels();
          }
        }, parent);
    return scan_controls_;
  }, object_attributes_);
  object_attributes_->addWidget(scan_object_page_);
}

void AttributesPanel::ensure_point_tag_page() {
  if (point_tag_scroll_) return;
  point_tag_scroll_ = new QScrollArea(object_attributes_);
  point_tag_scroll_->setFrameShape(QFrame::NoFrame);
  point_tag_scroll_->setWidgetResizable(true);
  point_tag_controls_ = new PointSelectionTagControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this] { canvas().activate_node_tool(); },
      [this](QString error) { shell_.show_warning(error); }, point_tag_scroll_->viewport());
  point_tag_scroll_->setWidget(point_tag_controls_);
  object_attributes_->addWidget(point_tag_scroll_);
  attribute_panels_dirty_.insert(point_tag_controls_);
}

void AttributesPanel::ensure_constraint_page() {
  if (constraint_tag_scroll_) return;
  constraint_tag_scroll_ = new QScrollArea(object_attributes_);
  constraint_tag_scroll_->setFrameShape(QFrame::NoFrame);
  constraint_tag_scroll_->setWidgetResizable(true);
  constraint_tag_controls_ = new ConstraintTagControls(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); },
      [this](QPoint global) { return canvas().constraint_target_at_global(global); },
      constraint_tag_scroll_->viewport());
  constraint_tag_controls_->pose_controls()->save_to_library = save_pose_to_library_;
  constraint_tag_scroll_->setWidget(constraint_tag_controls_);
  object_attributes_->addWidget(constraint_tag_scroll_);
  constraint_tag_basic_scroll_ = new QScrollArea(tab_pages());
  constraint_tag_basic_scroll_->hide();
  constraint_tag_basic_scroll_->setFrameShape(QFrame::NoFrame);
  constraint_tag_basic_scroll_->setWidgetResizable(true);
  constraint_tag_basic_scroll_->setWidget(constraint_tag_controls_->basic_page());
  attribute_panels_dirty_.insert(constraint_tag_controls_);
}

void AttributesPanel::ensure_graph_node_page() {
  if (graph_node_scroll_) return;
  graph_node_scroll_ = new QScrollArea(object_attributes_);
  graph_node_scroll_->setFrameShape(QFrame::NoFrame);
  graph_node_scroll_->setWidgetResizable(true);
  graph_node_attributes_ = new NodeGraphNodeAttributes(editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, graph_node_scroll_->viewport());
  graph_node_scroll_->setWidget(graph_node_attributes_);
  object_attributes_->addWidget(graph_node_scroll_);
  attribute_panels_dirty_.insert(graph_node_attributes_);
}

void AttributesPanel::set_save_pose_to_library(
    std::function<void(const vecto::core::Uuid&, const vecto::core::Uuid&)> save) {
  save_pose_to_library_ = std::move(save);
  if (constraint_tag_controls_) constraint_tag_controls_->pose_controls()->save_to_library = save_pose_to_library_;
}

void AttributesPanel::finish_tabs() {

  attributes_->addTab(slice001_controls_, QStringLiteral("Basic"));
  attributes_->addTab(object_attributes_, QStringLiteral("Object"));
  attributes_->addTab(transform_attributes_, QStringLiteral("Transform"));
  attributes_->addTab(appearance_attributes_, QStringLiteral("Appearance"));
  for (int i = 0; i < attributes_->count(); ++i)
    attributes_->tabBar()->setTabData(i, attributes_->tabText(i));
  refresh_attribute_tab_icons();
  connect(attributes_, &QTabWidget::currentChanged, this, [this](int) {
    if (configuring_attribute_tabs_) return;
    remember_attribute_tab();
    if (shell_.syncing()) shell_.apply_layout();
    else sync_panels();
  });
  auto& idle = IdlePrebuilder::shared();
  idle.enqueue(this, [this] { ensure_generate_output_page(); });
  idle.enqueue(this, [this] { ensure_text_page(); });
  idle.enqueue(this, [this] { ensure_boolean_page(); });
  idle.enqueue(this, [this] { ensure_generate_page(); });
  idle.enqueue(this, [this] { ensure_bend_page(); });
  idle.enqueue(this, [this] { ensure_physics_page(); });
  idle.enqueue(this, [this] { ensure_solid_page(); });
  idle.enqueue(this, [this] { ensure_solid_object_page(); });
  for (auto ensure : {&AttributesPanel::ensure_cloner_page, &AttributesPanel::ensure_effector_page,
                      &AttributesPanel::ensure_field_page, &AttributesPanel::ensure_null_page,
                      &AttributesPanel::ensure_mask_page, &AttributesPanel::ensure_instance_page,
                      &AttributesPanel::ensure_composition_page, &AttributesPanel::ensure_layout_page,
                      &AttributesPanel::ensure_point_generator_page, &AttributesPanel::ensure_point_cloud_page,
                      &AttributesPanel::ensure_paint_layer_page, &AttributesPanel::ensure_tracking_page,
                      &AttributesPanel::ensure_point_tag_page, &AttributesPanel::ensure_constraint_page})
    idle.enqueue(this, [this, ensure] { (this->*ensure)(); });
  appearance_attributes_->prebuild_effect_controls();
}

}  // namespace vecto_desktop
