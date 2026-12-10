#include "material_preview_panel.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "canvas_channel_picker.hpp"
#include "material_preview_surface.hpp"
#include "material_preview_textures.hpp"
#include "material_preview_view.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"

#include "solid/render/environment_presets.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QEvent>
#include <QtCore/QSignalBlocker>
#include <QtGui/QActionGroup>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <algorithm>

namespace vecto::ui::windows {

namespace {

// Displaced meshes are diced until each micro-edge spans about one screen pixel.
constexpr double kDefaultDicingRate = 1;

}  // namespace

MaterialPreviewPanel::MaterialPreviewPanel(core::EditorServices& editor, QWidget* parent)
    : QWidget(parent), editor_(editor) {
  setObjectName(QStringLiteral("MaterialPreviewPanel"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(6);

  // Display stays on the panel; the other view settings open from the Settings button beside it.
  auto* settings_menu = new QMenu(this);
  settings_menu->setObjectName(QStringLiteral("MaterialPreviewSettingsMenu"));
  auto* settings_panel = new QWidget(settings_menu);
  settings_panel->setObjectName(QStringLiteral("MaterialPreviewSettingsPanel"));
  settings_panel->setMinimumWidth(280);
  auto* settings_layout = new QVBoxLayout(settings_panel);
  settings_layout->setContentsMargins(8, 8, 8, 8);
  settings_layout->setSpacing(6);

  const auto combo = [](QWidget* owner, const char* id, const QString& accessible, QStringList items,
                        int initial) {
    auto* box = new QComboBox(owner);
    box->setObjectName(QString::fromLatin1(id));
    box->setAccessibleName(accessible);
    box->addItems(items);
    box->setCurrentIndex(initial);
    bind_combo_default(box, initial);
    bind_attribute_help(box);
    return box;
  };
  const auto labelled = [](QWidget* owner, QHBoxLayout* row, const QString& text, QWidget* field) {
    auto* label = new QLabel(text, owner);
    label->setBuddy(field);
    row->addWidget(label);
    row->addWidget(field, 1);
  };
  const auto settings_row = [settings_layout] {
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    settings_layout->addLayout(row);
    return row;
  };
  const auto numeric = [settings_panel](const QString& label, const char* id, double initial) {
    auto* field = new NumericField(label, initial, settings_panel);
    field->setObjectName(QString::fromLatin1(id) + QStringLiteral("Field"));
    field->editor()->setObjectName(QString::fromLatin1(id));
    field->editor()->setDefaultValue(initial);
    return field;
  };

  auto* display_row = new QHBoxLayout;
  display_row->setSpacing(6);
  display_ = combo(this, "MaterialPreviewDisplay", QStringLiteral("Preview display"), {QStringLiteral("Lit")}, 0);
  labelled(this, display_row, QStringLiteral("Display"), display_);
  auto* settings = new QToolButton(this);
  settings->setObjectName(QStringLiteral("MaterialPreviewSettings"));
  settings->setAccessibleName(QStringLiteral("3D Preview settings"));
  set_icon_button(settings, u"settings", attribute_tooltip(QStringLiteral("MaterialPreviewSettings")), {16, 16});
  bind_attribute_help(settings);
  settings->setPopupMode(QToolButton::InstantPopup);
  settings->setProperty("lucideMenuButton", true);  // No menu chevron over the icon.
  settings->setMenu(settings_menu);
  display_row->addWidget(settings);
  layout->addLayout(display_row);

  // The built-in meshes; refresh_mesh_choices() adds the document's models and GLB File….
  mesh_ = combo(settings_panel, "MaterialPreviewMesh", QStringLiteral("Preview mesh"),
                {QStringLiteral("Plane"), QStringLiteral("Cube"), QStringLiteral("Sphere"), QStringLiteral("Cylinder")},
                kDefaultMesh);
  refresh_mesh_choices();
  labelled(settings_panel, settings_row(), QStringLiteral("Mesh"), mesh_);

  QStringList environments{QStringLiteral("Studio Lights")};
  for (const auto& preset : solid::environment_presets) environments.push_back(QString::fromLatin1(preset.name));
  environment_ = combo(settings_panel, "MaterialPreviewEnvironment", QStringLiteral("Preview environment"),
                       environments, kDefaultEnvironment);
  labelled(settings_panel, settings_row(), QStringLiteral("Environment"), environment_);

  tiling_ = numeric(QStringLiteral("Tiling"), "MaterialPreviewTiling", 1);
  tiling_->editor()->setRange(1, 32);
  tiling_->editor()->setScrubRange(1, 8);
  tiling_->editor()->setDecimals(2);
  tiling_->editor()->setSingleStep(1);
  tiling_->editor()->setValue(1);
  bind_attribute_help(tiling_->editor());
  settings_row()->addWidget(tiling_, 1);

  dicing_rate_ = numeric(QStringLiteral("Dicing Rate"), "MaterialPreviewDicingRate", kDefaultDicingRate);
  dicing_rate_->editor()->setRange(.5, 64);
  dicing_rate_->editor()->setScrubRange(.5, 8);
  dicing_rate_->editor()->setDecimals(1);
  dicing_rate_->editor()->setSingleStep(.5);
  dicing_rate_->editor()->setSuffix(QStringLiteral(" px"));
  dicing_rate_->editor()->setValue(kDefaultDicingRate);
  bind_attribute_help(dicing_rate_->editor());
  settings_row()->addWidget(dicing_rate_, 1);

  auto* renderer_row = settings_row();
  renderer_ = combo(settings_panel, "MaterialPreviewRenderer", QStringLiteral("Preview renderer"),
                    {QStringLiteral("Filament"), QStringLiteral("Path Tracer")}, 0);
  labelled(settings_panel, renderer_row, QStringLiteral("Renderer"), renderer_);
  // A build without the path tracer renders with Filament only: the choice is hidden.
  if (!MaterialPreviewView::path_tracer_supported())
    for (int item = 0; item < renderer_row->count(); ++item)
      if (auto* widget = renderer_row->itemAt(item)->widget()) widget->hide();

  auto* settings_action = new QWidgetAction(settings_menu);
  settings_action->setDefaultWidget(settings_panel);
  settings_menu->addAction(settings_action);

  message_ = new QLabel(this);
  message_->setObjectName(QStringLiteral("MaterialPreviewMessage"));
  message_->setWordWrap(true);
  message_->hide();
  layout->addWidget(message_);
  model_message_ = new QLabel(this);
  model_message_->setObjectName(QStringLiteral("MaterialPreviewModelMessage"));
  model_message_->setWordWrap(true);
  model_message_->hide();
  layout->addWidget(model_message_);

  // The host takes the panel's free space; the view covers only its visible part.
  view_host_ = new QWidget(this);
  view_host_->setObjectName(QStringLiteral("MaterialPreviewViewHost"));
  view_host_->setMinimumSize(0, 0);
  view_host_->installEventFilter(this);
  installEventFilter(this);
  if (auto* holder = parentWidget()) holder->installEventFilter(this);
  layout->addWidget(view_host_, 1);
  view_ = new MaterialPreviewView(view_host_);
  view_->setMinimumSize(0, 0);
  bind_attribute_help(view_);
  view_->failed = [this](QString error) { show_message(error); };
  // A released renderer lost the textures handed to it: the next tick hands them again.
  view_->released = [this] { textures_.clear(view_->owner()); };
  // The path tracer draws the Material bindings from the published channel captures.
  const auto trace_channels = [this] {
    if (view_->renderer() != MaterialPreviewView::Renderer::path_tracer) return;
    adopt_channels();
    view_->set_material_channels(*channels_);
  };
  // Right-click on the view switches the renderer quickly; the same choice as Settings > Renderer.
  if (MaterialPreviewView::path_tracer_supported()) {
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
      QMenu menu(view_);
      menu.setObjectName(QStringLiteral("MaterialPreviewViewMenu"));
      menu.setToolTipsVisible(true);
      auto* group = new QActionGroup(&menu);
      for (int index = 0; index < renderer_->count(); ++index) {
        auto* action = menu.addAction(renderer_->itemText(index));
        const auto name = index == 0 ? QStringLiteral("MaterialPreviewRendererFilament")
                                     : QStringLiteral("MaterialPreviewRendererPathTracer");
        action->setObjectName(name);
        action->setToolTip(attribute_tooltip(name));
        action->setCheckable(true);
        action->setChecked(index == renderer_->currentIndex());
        group->addAction(action);
        connect(action, &QAction::triggered, renderer_, [this, index] { renderer_->setCurrentIndex(index); });
      }
      menu.exec(view_->mapToGlobal(position));
    });
  }
  connect(renderer_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, trace_channels](int index) {
    view_->set_renderer(index == 1 ? MaterialPreviewView::Renderer::path_tracer
                                   : MaterialPreviewView::Renderer::filament);
    trace_channels();
    // The tracer released the Filament renderer and its textures: a new one receives them again.
    if (view_->renderer() == MaterialPreviewView::Renderer::filament && material_) {
      textures_.clear(view_->owner());
      update_textures();
    }
  });
  connect(&timer_, &QTimer::timeout, this, trace_channels);

  connect(mesh_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
    mesh_chosen();
    store_settings();
  });
  connect(environment_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
    rebuild_frame();
    store_settings();
  });
  connect(display_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
    tick();
    store_settings();
  });
  connect(tiling_->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
    tick();
    store_settings();
  });
  connect(dicing_rate_->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
    rebuild_frame();
    store_settings();
  });
  connect(renderer_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { store_settings(); });
  view_->orbit_committed = [this] { store_settings(); };
  // Follows the selection, edits and the playhead while the panel is visible.
  timer_.setInterval(33);
  connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
}

MaterialPreviewPanel::~MaterialPreviewPanel() {
  // The view outlives these members while QWidget's destructor hides and deletes it.
  view_->released = nullptr;
  view_->failed = nullptr;
}

void MaterialPreviewPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  timer_.start();
  tick();
}

void MaterialPreviewPanel::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  timer_.stop();
  clear_channels();
}

bool MaterialPreviewPanel::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (type == QEvent::ParentChange && watched == this) {
    // The dock (or window) holding the panel clips it: follow its size too.
    if (auto* parent = parentWidget()) parent->installEventFilter(this);
  }
  if (type == QEvent::Resize || type == QEvent::Move || type == QEvent::Show || type == QEvent::ParentChange)
    QTimer::singleShot(0, this, [this] { place_view(); });
  return QWidget::eventFilter(watched, event);
}

void MaterialPreviewPanel::place_view() {
  // The host's rectangle clipped by every ancestor up to the window, in host coordinates.
  QRect visible = view_host_->rect();
  for (QWidget* widget = view_host_; widget && !widget->isWindow(); widget = widget->parentWidget()) {
    visible.translate(widget->pos());
    QWidget* parent = widget->parentWidget();
    visible &= parent->rect();
    // The dock host masks out the strip behind the bottom panel (the timeline and the Node
    // Graph), which a native view would still draw over: the view ends above the strip.
    const QRect covered = parent->property("workspaceCoveredBottom").toRect();
    if (!covered.isEmpty() && visible.right() >= covered.left() && visible.left() <= covered.right()) {
      // A strip starting above the view leaves it no room. (A rectangle with its bottom above
      // its top would count as a valid one again in the next intersection.)
      if (covered.top() <= visible.top()) {
        visible = QRect();
      } else {
        visible.setBottom(std::min(visible.bottom(), covered.top() - 1));
      }
    }
  }
  visible.translate(-view_host_->mapTo(view_host_->window(), QPoint{}));
  constexpr int kSmallest = 48;  // smaller than this, the preview shows nothing useful
  const bool fits = visible.width() >= kSmallest && visible.height() >= kSmallest;
  if (fits && view_->geometry() != visible) view_->setGeometry(visible);
  if (view_->isHidden() == fits) view_->setVisible(fits);
}

void MaterialPreviewPanel::show_message(const QString& text) {
  message_->setText(text);
  message_->setVisible(!text.isEmpty());
}

void MaterialPreviewPanel::follow_selection() {
  const auto& document = editor_.session.displayed_document();
  if (material_ && !core::is_material(document, *material_)) material_.reset();
  // The selected Material, or the last one while something else is selected.
  if (const auto& primary = editor_.session.selection().primary; primary && core::is_material(document, *primary))
    material_ = *primary;
}

void MaterialPreviewPanel::refresh_display_choices() {
  std::vector<std::pair<QString, core::GraphChannelView>> choices;
  if (material_)
    for (const auto& choice : canvas_channel_choices(editor_.session.displayed_document(), *material_))
      choices.emplace_back(choice.label, choice.view);
  if (choices == display_choices_) return;
  const auto current = display_->currentText();
  display_choices_ = std::move(choices);
  const QSignalBlocker block(display_);
  display_->clear();
  display_->addItem(QStringLiteral("Lit"));
  for (const auto& [label, view] : display_choices_) display_->addItem(label);
  display_->setCurrentIndex(std::max(0, display_->findText(current)));
}

std::optional<core::GraphChannelView> MaterialPreviewPanel::display_view() const {
  const auto chosen = display_->currentIndex() - 1;
  if (chosen < 0 || std::size_t(chosen) >= display_choices_.size()) return std::nullopt;
  return display_choices_[std::size_t(chosen)].second;
}

void MaterialPreviewPanel::resolve_surface() {
  auto next = material_preview_surface(editor_.session.displayed_document(), *material_, display_view(),
                                       tiling_->editor()->value());
  if (next == surface_) return;
  // The evaluator captures each channel the surface reads, also when no mesh uses the Material.
  if (next.requests != surface_.requests) {
    const auto result = editor_.evaluation.set_material_channel_preview(next.requests);
    if (!result.ok) show_message(QString::fromStdString(result.message));
    // Other captures are read: the shown ones are compared with the published ones again.
    published_.clear();
    rendered_state_.clear();
  }
  surface_ = std::move(next);
  rebuild_frame();
}

void MaterialPreviewPanel::adopt_channels() {
  if (!channels_) channels_ = std::make_shared<core::EvaluatedScene>();
  const auto& published = editor_.frame.scene().material_channels;
  if (published == published_) return;
  published_ = published;
  auto& shown = channels_->material_channels;
  const auto requested = [&](const std::string& key) {
    return std::ranges::find(surface_.requests, key, &core::MaterialChannelRequest::key) != surface_.requests.end();
  };
  const auto shows = [&](const std::string& key) {
    return std::ranges::find_if(shown, [&](const auto& entry) { return entry.first == key; }) != shown.end();
  };
  // The same rendered state published again (a zoom, a pan, a refinement, a frame the playback
  // cache filled): its captures draw what the shown ones draw, whatever they are made of.
  const auto& state = editor_.frame.rendered_state();
  const bool same_state = !state.empty() && state == rendered_state_;
  if (same_state && std::ranges::all_of(published, [&](const auto& entry) {
        return !entry.second || !requested(entry.first) || shows(entry.first);
      }))
    return;
  rendered_state_ = state;
  bool changed = std::erase_if(shown, [&](const auto& entry) { return !requested(entry.first); }) > 0;
  for (const auto& [key, capture] : published) {
    if (!capture || !requested(key)) continue;
    const auto kept = std::ranges::find_if(shown, [&](const auto& entry) { return entry.first == key; });
    if (kept == shown.end()) {
      shown.emplace_back(key, capture);
      changed = true;
    } else if (kept->second != capture && !core::same_material_channel_capture(*kept->second, *capture)) {
      kept->second = capture;
      changed = true;
    }
  }
  // A new identity lets the texture store drop what no shown capture reads any more.
  if (changed) channels_->paint_identity = std::make_shared<const std::uint8_t>(0);
}

void MaterialPreviewPanel::update_textures() {
  // New captures (an edit) reach the mesh with the canvas's own published frame.
  adopt_channels();
  if (textures_.update(*channels_, surface_.material.program_textures, view_->owner())) rebuild_frame();
  if (const auto error = QString::fromStdString(textures_.error()); error != texture_error_) {
    texture_error_ = error;
    show_message(error);
  }
}

void MaterialPreviewPanel::clear_channels() {
  if (!surface_.requests.empty()) (void)editor_.evaluation.set_material_channel_preview({});
  surface_ = {};
  textures_.clear(view_->owner());
  if (channels_) channels_->material_channels.clear();
  published_.clear();
  rendered_state_.clear();
}

void MaterialPreviewPanel::tick() {
  // The strip the bottom panel covers changes without an event of this panel.
  place_view();
  // A dock behind another tab stays shown for Qt and receives no hide event. Only an empty
  // visible region tells that no part of this panel is on screen.
  if (visibleRegion().isEmpty() || !editor_.session.document_open()) return;
  if (editor_.session.document_session_generation() != restored_session_) restore_settings();
  const auto shown = material_;
  follow_selection();
  if (material_ != shown) store_settings();
  refresh_display_choices();
  refresh_mesh_choices();
  if (!material_) {
    if (!surface_.requests.empty()) {
      clear_channels();
      rebuild_frame();
    }
    return;
  }
  resolve_surface();
  update_textures();
}

void MaterialPreviewPanel::rebuild_frame() {
  if (!material_) {
    view_->set_frame({});
    return;
  }
  const auto shape = preview_shape();
  if (!shape.source) {
    view_->set_frame({});
    return;
  }
  // The Material's live channels once all are drawn; the neutral defaults of section 8 before.
  core::ResolvedSurfaceMaterial resolved;
  if (textures_.ready()) {
    resolved = surface_.material;
  } else {
    resolved.material = *material_;
    resolved.surface.base_color = {.5f, .5f, .5f, 1};
    resolved.surface.metallic = 0;
    resolved.surface.roughness = .5f;
  }
  resolved.surface.double_sided = resolved.surface.double_sided || shape.double_sided;
  auto frame = std::make_shared<core::GltfFrame>();
  frame->source = shape.source;
  frame->settings.ground = false;
  frame->settings.shadows = false;
  frame->settings.clip = -1;
  frame->dicing_rate = dicing_rate_->editor()->value();
  const auto environment = environment_->currentIndex();
  if (environment > 0) {
    frame->environment_preset = std::size_t(environment - 1);
    for (auto& light : frame->settings.lights) light.enabled = false;
  }
  // Every primitive of the mesh or model shows the Material.
  frame->surface_materials = material_preview_surfaces(*shape.source, resolved);
  frame->node_visibility.assign(shape.source->nodes.size(), true);
  view_->set_frame(std::move(frame));
}

}  // namespace vecto::ui::windows
