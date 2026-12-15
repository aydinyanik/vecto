#include "node_fx_controls.hpp"
#include "data_link_controls.hpp"
#include "property_link_controls.hpp"
#include "vecto/core/data_link.hpp"
#include "track_link_controls.hpp"
#include "tracking_field_link.hpp"
#include "vecto/core/track_link.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "../field_menu_command.hpp"
#include "ui_icons.hpp"
#include "../system_cursor.hpp"
#include <QtGui/QEnterEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtGui/QTabletEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
void paint_node_fx_indicator(QPainter& painter, QRect rect, const QWidget& theme, bool enabled, bool hovered) {
  const auto glyph = rect.adjusted(8, 8, -8, -8);
  const auto color = enabled && hovered ? QByteArrayLiteral("#FFFFFF") : QByteArrayLiteral("#F09A52");
  painter.drawPixmap(glyph.topLeft(), ui_icon_pixmap(u"sparkles", glyph.size(), color, theme.devicePixelRatioF()));
}
namespace {
using K = core::PropertyGraphNodeKind;
QToolButton* header_button(QWidget* parent, QStringView icon, const QString& tip, std::function<void()> action) {
  auto* button = new QToolButton(parent);
  button->setIcon(QIcon(ui_icon_pixmap(icon, {14, 14}, "#B8B7B2", parent->devicePixelRatioF())));
  button->setToolTip(tip); button->setAccessibleName(tip); button->setAutoRaise(true);
  button->setFixedSize(24, 24); button->setFocusPolicy(Qt::NoFocus);
  QObject::connect(button, &QToolButton::clicked, parent, std::move(action));
  return button;
}
} // namespace

std::function<void(core::NodeGraphRef, std::optional<core::Uuid>)>& node_graph_navigation() {
  static std::function<void(core::NodeGraphRef, std::optional<core::Uuid>)> navigate;
  return navigate;
}

std::function<void(core::NodeGraphRef, core::Uuid)>& node_graph_selection() {
  static std::function<void(core::NodeGraphRef, core::Uuid)> select;
  return select;
}
std::function<void(core::NodeGraphRef)>& node_graph_show() {
  static std::function<void(core::NodeGraphRef)> show;
  return show;
}

std::optional<core::NodeGraphRef> material_graph_ref(const core::Document& document, const core::Uuid& material) {
  if (core::is_material(document, material)) {
    if (const auto* tag = core::material_channel_graph(document, material))
      return core::NodeGraphRef{material, tag->id};
    return std::nullopt;
  }
  if (const auto* graph = document.surface_materials.graph(material))
    return core::NodeGraphRef{material, graph->id};
  return std::nullopt;
}

NodeFxStackControls::NodeFxStackControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, bool reorderable, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)), reorderable_(reorderable) {
  setObjectName(QStringLiteral("nodeFxStackControls"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(10);
}

void NodeFxStackControls::setTargets(std::vector<core::AnimationPropertyAddress> targets) {
  if (targets == targets_) return;
  targets_ = std::move(targets); refresh_.reset(); refresh();
}

bool NodeFxStackControls::empty() const { return count_ == 0; }

std::vector<NodeFxStackControls::Section> NodeFxStackControls::sections(const core::Uuid& owner, std::string_view property) const {
  std::vector<Section> result;
  const auto& document = editor_.session.document();
  const auto* object = document.object_of(owner);
  if (!object) return result;
  const auto refs = property.empty() ? std::vector<core::NodeGraphRef>{} : core::graphs_writing_property(document, owner, property);
  for (const auto& tag : object->node_graphs) {
    if (!property.empty() && std::ranges::find(refs, core::NodeGraphRef{owner, tag.id}) == refs.end()) continue;
    Section section{{owner, tag.id}, {owner, tag.id}, {}};
    if (!tag.instance_tag.empty()) section.source = {tag.instance_owner, tag.instance_tag};
    section.link = tag.instance_tag.empty() && core::property_link(document, owner, tag).has_value();
    if (const auto* source = core::graph_instance_source(document, tag))
      for (const auto& node : source->nodes) {
        if (node.kind == K::group) section.placements.push_back(node.id);
        if (node.kind == K::curve_map) section.curves.push_back(node.id);
        if (core::graph_is_query(node.kind)) section.targets.push_back(node.id);
      }
    result.push_back(std::move(section));
  }
  return result;
}

std::vector<core::NodeGraphRef> NodeFxStackControls::links(const core::NodeGraphRef& link) const {
  std::vector<core::NodeGraphRef> result{link};
  const auto& document = editor_.session.document();
  const auto* tag = core::node_graph(document, link);
  const auto parsed = tag ? core::property_link(document, link.owner, *tag) : std::nullopt;
  if (!parsed) return result;
  for (const auto& target : targets_) {
    if (target.property.empty()) continue;
    for (const auto& ref : core::graphs_writing_property(document, target.owner, target.property)) {
      const auto* other = core::node_graph(document, ref);
      const auto match = other ? core::property_link(document, ref.owner, *other) : std::nullopt;
      if (match && match->target == parsed->target && std::ranges::find(result, ref) == result.end()) result.push_back(ref);
    }
  }
  return result;
}

// Every placement of `definition` in the targets' stacks, deduplicated so that
// linked instances edit their shared source once.
std::vector<core::AnimationPropertyAddress> NodeFxStackControls::addresses(const core::Uuid& definition, std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor_.session.document();
  std::vector<core::Uuid> owners;
  for (const auto& target : targets_) if (std::ranges::find(owners, target.owner) == owners.end()) owners.push_back(target.owner);
  for (const auto& owner : owners) {
    const auto property = std::ranges::find(targets_, owner, &core::AnimationPropertyAddress::owner)->property;
    for (const auto& section : sections(owner, property)) {
      const auto* graph = core::node_graph(document, section.source);
      if (!graph) continue;
      for (const auto& id : section.placements) {
        const auto* node = core::graph_node(*graph, id);
        if (!node || node->group_definition != definition) continue;
        if (field.starts_with("socket.")) {
          const auto sockets = core::graph_group_sockets(document, *node, false);
          const auto at = std::ranges::find_if(sockets, [&](const auto& spec) {
            return field == "socket." + spec.id.text() || field.starts_with("socket." + spec.id.text() + ".");
          });
          if (at == sockets.end() || core::graph_input(*node, static_cast<std::size_t>(at - sockets.begin()))) continue;
        }
        const core::AnimationPropertyAddress address{section.source.owner, core::graph_parameter_property(section.source.tag, id, field)};
        if (core::animation_base_value(document, address.owner, address.property) && std::ranges::find(result, address) == result.end())
          result.push_back(address);
      }
    }
  }
  return result;
}

void NodeFxStackControls::refresh() {
  if (targets_.empty()) { if (count_) rebuild({}); return; }
  const auto stack = sections(targets_.front().owner, targets_.front().property);
  // Structure: graph identities, order, names, links and interface schemas. Sampled values never rebuild.
  std::vector<std::string> structure;
  for (const auto& target : targets_) structure.push_back(target.owner.text() + ':' + target.property);
  for (const auto& section : stack) {
    const auto* tag = core::node_graph(editor_.session.document(), section.graph);
    const auto* source = core::node_graph(editor_.session.document(), section.source);
    structure.push_back(section.graph.tag.text() + ':' + section.source.owner.text() + ':' + section.source.tag.text() + ':' +
        (tag ? tag->name + (tag->enabled ? "+" : "-") : std::string{}));
    for (const auto& id : section.placements) {
      const auto* node = source ? core::graph_node(*source, id) : nullptr;
      if (!node) continue;
      std::string schema = id.text() + ':' + node->group_definition.text();
      for (const auto& socket : core::graph_group_sockets(editor_.session.document(), *node, false))
        schema += ':' + socket.id.text() + std::to_string(static_cast<int>(socket.type));
      for (std::size_t port = 0; port < node->inputs.size(); ++port) schema += node->inputs[port] ? '1' : '0';
      structure.push_back(std::move(schema));
    }
    for (const auto& id : section.targets)
      if (const auto* node = source ? core::graph_node(*source, id) : nullptr)
        structure.push_back("target:" + id.text() + ':' + node->reference.target.text() + ':' + node->scope);
    if (section.link) structure.push_back("link");
    for (const auto& id : section.curves) {
      const auto* node = source ? core::graph_node(*source, id) : nullptr;
      if (node) structure.push_back("curve:" + id.text() + (core::graph_input(*node, 1) ? "1" : "0") + (core::graph_input(*node, 2) ? "1" : "0") +
          (core::graph_input(*node, 3) ? "1" : "0") + (core::graph_input(*node, 4) ? "1" : "0"));
    }
  }
  if (refresh_.update(editor_, {}, std::move(structure), true)) return;
  rebuild(stack);
}

void NodeFxStackControls::rebuild(const std::vector<Section>& stack) {
  auto* body = static_cast<QVBoxLayout*>(layout());
  // Hide and detach replaced sections now so the new size hint excludes them
  // before their deferred deletion runs.
  while (auto* item = body->takeAt(0)) {
    if (auto* widget = item->widget()) { widget->hide(); widget->setParent(nullptr); widget->deleteLater(); }
    delete item;
  }
  count_ = stack.size();
  const auto& document = editor_.session.document();
  for (std::size_t index = 0; index < stack.size(); ++index) {
    const auto& section = stack[index];
    const auto* tag = core::node_graph(document, section.graph);
    const auto* source = core::node_graph(document, section.source);
    if (!tag) continue;
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("nodeFxSection"));
    card->setStyleSheet(QStringLiteral("#nodeFxSection{background:#252723;border:1px solid #3A3D38;border-radius:8px;}"));
    auto* column = new QVBoxLayout(card); column->setContentsMargins(8, 6, 8, 8); column->setSpacing(6);
    auto* header = new QHBoxLayout; header->setSpacing(4);
    auto* icon = new QLabel(card);
    icon->setPixmap(ui_icon_pixmap(tag->preset.empty() ? QStringView(u"workflow") : QStringView(u"sparkles"), {16, 16},
        tag->enabled ? "#B4DDD1" : "#858984", devicePixelRatioF()));
    header->addWidget(icon);
    auto* title = new QLabel(QString::fromStdString(tag->name) + (tag->instance_tag.empty() ? QString{} : QStringLiteral("  · instance")) +
        (tag->enabled ? QString{} : QStringLiteral("  · disabled")), card);
    title->setStyleSheet(QStringLiteral("color:%1;font-weight:600;").arg(tag->enabled ? "#D1CDC6" : "#858984"));
    header->addWidget(title, 1);
    const auto ref = section.graph;
    if (reorderable_) {
      auto* up = header_button(card, u"chevron-up", QStringLiteral("Move up (evaluates earlier)"), [this, ref, index] {
        if (index) { const auto result = editor_.node_graphs.move_node_graph(ref, index - 1); if (!result.ok) failed_(QString::fromStdString(result.message)); changed_(); }
      });
      auto* down = header_button(card, u"chevron-down", QStringLiteral("Move down (evaluates later)"), [this, ref, index] {
        const auto result = editor_.node_graphs.move_node_graph(ref, index + 1); if (!result.ok) failed_(QString::fromStdString(result.message)); changed_();
      });
      up->setEnabled(index > 0); down->setEnabled(index + 1 < stack.size());
      header->addWidget(up); header->addWidget(down);
    }
    const auto first = section.placements.empty() ? std::optional<core::Uuid>{} : std::optional{section.placements.front()};
    header->addWidget(header_button(card, u"workflow", QStringLiteral("Open in Node Editor"), [ref = section.source, first] {
      if (node_graph_navigation()) node_graph_navigation()(ref, first);
    }));
    column->addLayout(header);
    bool controls{};
    const auto track_link = section.link && core::track_link_tag(*tag) ? core::property_link(document, ref.owner, *tag) : std::nullopt;
    const bool pixels = track_link && track_link->track && core::track_link_pixels(document, ref.owner, *track_link);
    if (source) for (const auto& id : section.placements) {
      const auto* node = core::graph_node(*source, id);
      if (!node) continue;
      const auto definition = node->group_definition;
      auto* group = new NodeGraphGroupControls(editor_, *node,
          [this, definition](std::string_view field) { return addresses(definition, field); }, changed_, failed_, card, true);
      if (pixels) group->setInputUnit("Offset", QStringLiteral("px"), 1);  // a track link's Offset moves in pixels, like Position
      refresh_.bind_sampled([group] { group->refresh(); });
      column->addWidget(group); controls = true;
    }
    if (source) for (const auto& id : section.targets) {
      const auto* node = core::graph_node(*source, id);
      if (!node) continue;
      // Track Samples pick a track; a track link's own controls below hold its picker.
      if (core::graph_samples_track(node->kind)) {
        if (!section.link) {
          column->addWidget(make_track_sample_row(editor_, section.source, id, changed_, failed_, card));
          controls = true;
        }
        continue;
      }
      const bool clip = node->kind == K::clip_timing, field = node->kind == K::sample_field;
      const bool sound = tag->preset == "audio_reactive";
      const auto source_ref = section.source;
      auto* row = new QHBoxLayout; row->setSpacing(6);
      auto* label = new QLabel(clip ? QStringLiteral("Clip") : field ? (sound ? QStringLiteral("Sound") : QStringLiteral("Field")) : QStringLiteral("Surface"), card);
      label->setMinimumWidth(56); row->addWidget(label);
      auto* picker = new ObjectReferencePicker({
          [this, source_ref, id](std::optional<core::Uuid> target) { pickTarget(source_ref, id, std::move(target)); },
          [this](const core::Uuid& object) { return QString::fromStdString(std::string(editor_.session.document().name_of(object))); }}, card);
      picker->setLabels(label->text(), clip ? QStringLiteral("Active clip") : QStringLiteral("Drop or pick an object"),
          QStringLiteral("Drop an Object Manager row here, or pick from the Object Manager"),
          clip ? QStringLiteral("Use the clip under the playhead") : QStringLiteral("Clear the target"));
      picker->setReference(node->reference.absolute && !node->reference.target.empty() ? std::optional{node->reference.target} : std::nullopt);
      row->addWidget(picker, 1);
      column->addLayout(row); controls = true;
    }
    if (section.link && core::track_link_tag(*tag)) {
      // Link to Track: the track, output, space, mode, Hold and Active (Strength/Offset are the group rows).
      auto* link = new TrackLinkControls(editor_, [this, ref] { return links(ref); }, [this] {
        changed_();
        QTimer::singleShot(0, this, [this] { refresh(); });
      }, failed_, card);
      refresh_.bind_sampled([link] { link->refresh(); });
      column->addWidget(link); controls = true;
    } else if (section.link && core::data_link_tag(*tag)) {
      // Link to Data Source: the source, column and keyable Data Table rows (data-sources.md 8.4).
      auto* link = new DataLinkControls(editor_, [this, ref] { return links(ref); }, [this] {
        changed_();
        QTimer::singleShot(0, this, [this] { refresh(); });
      }, failed_, card);
      refresh_.bind_sampled([link] { link->refresh(); });
      column->addWidget(link); controls = true;
    } else if (section.link) {
      // Rewiring changes the Curve Map ranges and the card title: refresh the stack too.
      auto* link = new PropertyLinkControls(editor_, [this, ref] { return links(ref); }, [this] {
        changed_();
        QTimer::singleShot(0, this, [this] { refresh(); });
      }, failed_, card);
      refresh_.bind_sampled([link] { link->refresh(); });
      column->addWidget(link); controls = true;
    }
    if (source) for (const auto& id : section.curves) {
      const auto* node = core::graph_node(*source, id);
      if (!node) continue;
      // Ranges and curve of this graph's own Curve Map; the wired Value is not a setting.
      static const core::NativeGraphNodeType ranges = [] {
        auto type = curve_map_controls();
        type.properties.erase(type.properties.begin());
        return type;
      }();
      const auto owner = section.source.owner, tag = section.source.tag;
      auto* curve = new NodeGraphNativeControls(editor_, *node, [this, owner, tag, id](std::string_view field) {
        std::vector<core::AnimationPropertyAddress> result;
        const auto* graph = core::node_graph(editor_.session.document(), {owner, tag});
        const auto* current = graph ? core::graph_node(*graph, id) : nullptr;
        if (!current) return result;
        if (field.starts_with("input.") && core::graph_input(*current, static_cast<std::size_t>(field.back() - '0'))) return result;
        const core::AnimationPropertyAddress address{owner, core::graph_parameter_property(tag, id, field)};
        if (field.starts_with("profile.") || core::animation_base_value(editor_.session.document(), owner, address.property)) result.push_back(address);
        return result;
      }, changed_, failed_, card, &ranges);
      refresh_.bind_sampled([curve] { curve->refresh(); });
      column->addWidget(curve); controls = true;
    }
    if (!controls) {
      auto* hint = new QLabel(QStringLiteral("No exposed controls. Group nodes and expose inputs to tweak them here."), card);
      hint->setWordWrap(true); hint->setStyleSheet(QStringLiteral("color:#858B88;"));
      column->addWidget(hint);
    }
    body->addWidget(card);
  }
  if (stack.empty()) {
    auto* hint = new QLabel(QStringLiteral("No node graphs. Right-click a property and choose Node FX to add one."), this);
    hint->setWordWrap(true); hint->setStyleSheet(QStringLiteral("color:#858B88;"));
    body->addWidget(hint);
  }
  body->addStretch(1);
}

void add_object_node_fx_menu(QMenu& menu, core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed) {
  // Object presets target Text Content; numeric presets live on property fields.
  const std::string property(core::kGraphTextContent);
  std::vector<core::AnimationPropertyAddress> targets;
  for (const auto& owner : editor.session.inspected_selection().ordered) targets.push_back({owner, property});
  QMenu* fx{};
  std::map<std::string_view, QMenu*> categories;
  for (const auto& preset : core::node_presets()) {
    const bool supported = std::ranges::any_of(targets, [&](const auto& target) {
      return core::node_preset_supports(editor.session.document(), target.owner, target.property, preset.id); });
    if (!supported) continue;
    if (!fx) {
      fx = menu.addMenu(QStringLiteral("Node FX"));
      fx->setObjectName(QStringLiteral("objectNodeFxMenu"));
      fx->setIcon(QIcon(ui_icon_pixmap(u"sparkles", {16, 16}, "#B8B7B2", menu.devicePixelRatioF())));
    }
    auto*& category = categories[preset.category];
    if (!category) category = fx->addMenu(QString::fromUtf8(preset.category.data(), static_cast<qsizetype>(preset.category.size())));
    auto* action = category->addAction(QString::fromUtf8(preset.name.data(), static_cast<qsizetype>(preset.name.size())));
    action->setObjectName(QStringLiteral("objectNodeFxPreset.") + QString::fromUtf8(preset.id.data(), static_cast<qsizetype>(preset.id.size())));
    QObject::connect(action, &QAction::triggered, &menu, [&editor, targets, changed, failed, id = std::string(preset.id)] {
      std::vector<core::AnimationPropertyAddress> eligible;
      for (const auto& target : targets) if (core::node_preset_supports(editor.session.document(), target.owner, target.property, id)) eligible.push_back(target);
      const auto result = editor.node_graphs.apply_node_preset(eligible, id);
      if (!result.ok) failed(QString::fromStdString(result.message));
      changed();
    });
  }
  if (fx) menu.addSeparator();
}

void NodeFxStackControls::pickTarget(const core::NodeGraphRef& source, const core::Uuid& node, std::optional<core::Uuid> target) {
  const auto* graph = core::node_graph(editor_.session.document(), source);
  const auto* query = graph ? core::graph_node(*graph, node) : nullptr;
  if (!query) return;
  const auto& document = editor_.session.document();
  if (target && query->kind == K::sample_field) {
    const auto* field = document.find_field(*target);
    const bool sound = graph->preset == "audio_reactive";
    if (!field || (sound && field->kind != core::FieldKind::sound)) { failed_(sound ? "Pick a Sound Field" : "Pick a Field"); return; }
  }
  if (target && query->kind == K::clip_timing) {
    const auto* image = document.raster.find_image(*target);
    if (!image || !image->video) { failed_("Pick a video clip"); return; }
  }
  auto next = *graph;
  auto& reference = std::ranges::find(next.nodes, node, &core::PropertyGraphNode::id)->reference;
  // Clip Timing without a target follows the active clip (owner-relative default).
  reference = target ? core::GraphObjectReference{true, *target, {}}
      : query->kind == K::clip_timing ? core::GraphObjectReference{} : core::GraphObjectReference{true, {}, {}};
  const auto result = editor_.node_graphs.replace_node_graph(source, std::move(next));
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

namespace {
// The widget under a press. A pen press counts once, at its window: widgets ignore tablet events,
// so Qt walks each one up to the top level, which would read as a press outside.
QWidget* press_target(QObject* watched, const QSinglePointEvent& pointer) {
  if (pointer.type() != QEvent::TabletPress) return qobject_cast<QWidget*>(watched);
  auto* window = qobject_cast<QWindow*>(watched);
  if (!window) return nullptr;
  auto* root = QWidget::find(window->winId());
  if (!root) return nullptr;
  auto* child = root->childAt(pointer.position().toPoint());
  return child ? child : root;
}
}  // namespace

NodeFxFlyout::NodeFxFlyout(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed)
  : QFrame(nullptr) {
  setObjectName(QStringLiteral("nodeFxFlyout"));
  setAccessibleName(QStringLiteral("Node FX controls"));
  setAttribute(Qt::WA_DeleteOnClose, false);
  // A press on a label or margin stops here instead of reaching the window as a press outside.
  setAttribute(Qt::WA_NoMousePropagation);
  qApp->installEventFilter(this);
  setStyleSheet(QStringLiteral("#nodeFxFlyout{background:#20211E;border:1px solid #41433D;border-radius:10px;}"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(8, 8, 8, 8);
  stack_ = new NodeFxStackControls(editor, std::move(changed), std::move(failed), false, this);
  stack_->setMinimumWidth(300);
  layout->addWidget(stack_);
}

void NodeFxFlyout::showFor(QWidget& anchor, std::vector<core::AnimationPropertyAddress> targets) {
  row_press_.reset();
  stack_->setTargets(std::move(targets));
  stack_->refresh();
  // Shrink as well as grow when the stack changed since the last opening.
  stack_->layout()->activate(); layout()->activate();
  auto* window = anchor.window();
  if (parentWidget() != window) {
#ifdef Q_OS_WIN
    // The canvas, timeline and node editor present through their own GPU windows, which
    // draw over child windows; like the reference preview, a frameless tool window above
    // the application window stays visible.
    setParent(window, Qt::Tool | Qt::FramelessWindowHint);
#else
    setParent(window);
#endif
#ifdef __linux__
    // Like the appearance popover: its own native layer so raise() puts it above the
    // native canvas, without promoting the shell's other widgets.
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
#endif
  }
  resize(sizeHint());
  // Inside the canvas area, at the edge facing the anchor's panel, so the side panels
  // (Object Manager, inspector) stay usable; otherwise below the anchor in its window.
  const auto anchor_rect = QRect(anchor.mapTo(window, QPoint{}), anchor.size());
  auto area = window->rect().adjusted(8, 8, -8, -8);
  auto at = QPoint{anchor_rect.left(), anchor_rect.bottom() + 4};
  if (auto* viewport = window->findChild<QWidget*>(QStringLiteral("workspaceViewport")); viewport && viewport->isVisible()) {
    const auto canvas = QRect(viewport->mapTo(window, QPoint{}), viewport->size()).adjusted(8, 8, -8, -8);
    if (!canvas.contains(anchor_rect.center())) {
      area = canvas;
      at = {anchor_rect.center().x() > canvas.center().x() ? canvas.right() - width() : canvas.left(), anchor_rect.top()};
    }
  }
  at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - width())));
  at.setY(std::clamp(at.y(), area.top(), std::max(area.top(), area.bottom() - height())));
#ifdef Q_OS_WIN
  at = window->mapToGlobal(at);
#endif
  move(at); show(); raise(); setFocus(Qt::OtherFocusReason);
}

bool NodeFxFlyout::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  const bool press = type == QEvent::MouseButtonPress || type == QEvent::TabletPress;
  const bool release = type == QEvent::MouseButtonRelease || type == QEvent::TabletRelease;
  if (!isVisible() || (!press && !release)) return QFrame::eventFilter(watched, event);
  const auto& pointer = *static_cast<QSinglePointEvent*>(event);
  const auto global = pointer.globalPosition().toPoint();
  if (release) {
    const auto start = std::exchange(row_press_, std::nullopt);
    if (start && (global - *start).manhattanLength() < QApplication::startDragDistance()) hide();
    return QFrame::eventFilter(watched, event);
  }
  auto* target = press_target(watched, pointer);
  if (!target) return QFrame::eventFilter(watched, event);
  row_press_.reset();
  const bool keep = target == this || isAncestorOf(target) || (anchor_ && (target == anchor_ || anchor_->isAncestorOf(target))) ||
      (target->window() && target->window()->windowType() == Qt::Popup);
  if (keep) return QFrame::eventFilter(watched, event);
  // Object Manager rows drag into the source pickers: only the release tells a click from a drag.
  bool row{};
  for (auto* cursor = target; !row && cursor; cursor = cursor->parentWidget())
    row = cursor->objectName() == QStringLiteral("objectManagerRows");
  if (row && pointer.button() == Qt::LeftButton) row_press_ = global;
  else hide();
  return QFrame::eventFilter(watched, event);
}

void NodeFxFlyout::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { hide(); event->accept(); return; }
  QFrame::keyPressEvent(event);
}

AttributeNodeButton::AttributeNodeButton(QWidget* parent) : QAbstractButton(parent) {
  setObjectName(QStringLiteral("attributeNodeButton"));
  setCursor(system_cursor(Qt::ArrowCursor)); setFocusPolicy(Qt::NoFocus);
  setAttribute(Qt::WA_NoSystemBackground);
  setAccessibleName(QStringLiteral("Node FX"));
}

void AttributeNodeButton::enterEvent(QEnterEvent* event) { QAbstractButton::enterEvent(event); update(); }

void AttributeNodeButton::leaveEvent(QEvent* event) { QAbstractButton::leaveEvent(event); update(); }

void AttributeNodeButton::mouseDoubleClickEvent(QMouseEvent* event) {
  event->accept();
  if (doubleClicked) doubleClicked();
}

void AttributeNodeButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  paint_node_fx_indicator(painter, rect(), *this, isEnabled(), underMouse());
}

AttributeNodeBinding::AttributeNodeBinding(core::EditorServices& editor, ui::ScrubbableDoubleSpinBox* field,
    std::function<void()> changed, std::function<void(QString)> failed)
  : QObject(field), editor_(editor), field_(field), changed_(std::move(changed)), failed_(std::move(failed)) {
  button_ = new AttributeNodeButton(field);
  button_->hide();
  // A click toggles the flyout; a double-click opens the Node Graph instead.
  connect(button_, &QAbstractButton::clicked, this, [this] {
    if (!button_ || !field_ || graphs_.empty()) return;
    if (flyout_ && flyout_->isVisible()) { flyout_->hide(); return; }
    if (!flyout_) flyout_ = new NodeFxFlyout(editor_, changed_, failed_);
    flyout_->setAnchor(button_);
    flyout_->showFor(*field_, targets_);
  });
  button_->doubleClicked = [this] { if (flyout_) flyout_->hide(); openGraph(); };
}

AttributeNodeBinding::~AttributeNodeBinding() {
  // The owner detaches the indicator while the field is alive (releaseField); as the
  // field's child this also runs mid-way through the field's destruction.
  delete flyout_.data();
  delete button_;
}

void AttributeNodeBinding::refresh(const std::vector<core::AnimationPropertyAddress>& addresses) {
  // Every inspector field refreshes here on each edit and frame: keep it to a
  // cheap graph-presence check; preset eligibility is resolved when the menu opens.
  addresses_ = addresses; targets_.clear(); graphs_.clear();
  for (const auto& address : addresses) {
    const auto* object = editor_.session.document().object_of(address.owner);
    if (!object || object->node_graphs.empty()) continue;
    const auto graphs = core::graphs_writing_property(editor_.session.document(), address.owner, address.property);
    if (graphs.empty()) continue;
    targets_.push_back(address);
    for (const auto& graph : graphs) if (std::ranges::find(graphs_, graph) == graphs_.end()) graphs_.push_back(graph);
  }
  const bool driven = !graphs_.empty();
  field_->setAuxiliaryTrailingWidget(driven ? button_.data() : nullptr);
  button_->setVisible(driven);
  if (!driven) return;
  QStringList names;
  for (const auto& graph : graphs_) if (const auto* tag = core::node_graph(editor_.session.document(), graph)) names.push_back(QString::fromStdString(tag->name));
  const auto tip = QStringLiteral("Driven by %1\nClick for Node FX controls · Double-click to open the Node Graph").arg(names.join(QStringLiteral(" → ")));
  if (button_->toolTip() != tip) button_->setToolTip(tip);
}

void AttributeNodeBinding::addContextActions(QMenu& menu) {
  std::vector<core::AnimationPropertyAddress> presettable;
  std::optional<core::GraphWriteProperty> spec;
  for (const auto& address : addresses_)
    if (const auto target = core::node_preset_target(editor_.session.document(), address.owner, address.property)) {
      presettable.push_back(address); if (!spec) spec = target;
    }
  if (presettable.empty()) return;
  // A Vec2D field offers the whole property or just this field's component.
  const auto components = core::node_preset_components(*spec);
  const auto component = std::ranges::find(components, presettable.front().property, &std::pair<std::string, std::string>::first);
  const auto whole = QString::fromStdString(spec->label);
  auto* fx = menu.addMenu(QStringLiteral("Node FX"));
  fx->setObjectName(QStringLiteral("nodeFxPresetMenu"));
  fx->setIcon(QIcon(ui_icon_pixmap(u"sparkles", {16, 16}, "#B8B7B2", menu.devicePixelRatioF())));
  std::map<std::string_view, QMenu*> categories;
  for (const auto& preset : core::node_presets()) {
    // Only presets this property supports (e.g. Stick to Surface needs Position).
    if (!core::node_preset_supports(editor_.session.document(), presettable.front().owner, presettable.front().property, preset.id)) continue;
    auto*& category = categories[preset.category];
    if (!category) category = fx->addMenu(QString::fromUtf8(preset.category.data(), static_cast<qsizetype>(preset.category.size())));
    const auto name = QString::fromUtf8(preset.name.data(), static_cast<qsizetype>(preset.name.size()));
    const auto id = QString::fromUtf8(preset.id.data(), static_cast<qsizetype>(preset.id.size()));
    const auto add = [&](QMenu* parent, const QString& label, const QString& object, bool component_only) {
      auto* action = parent->addAction(label);
      action->setObjectName(object);
      action->setEnabled(field_->isEnabled() && !field_->property("solvedField").toBool()); // a Solved Camera channel is read-only
      connect(action, &QAction::triggered, this, [this, id = std::string(preset.id), targets = presettable, component_only] {
        ui::run_field_menu_command(field_, this, [this, id, targets, component_only] {
          const auto result = editor_.node_graphs.apply_node_preset(targets, id, component_only);
          if (!result.ok) failed_(QString::fromStdString(result.message));
          changed_();
        });
      });
    };
    if (components.empty() || component == components.end() || !core::node_preset_allows_component(preset.id)) {
      add(category, name, QStringLiteral("nodeFxPreset.") + id, false); continue;
    }
    auto* choices = category->addMenu(name);
    QStringList axes;
    for (const auto& [property, axis] : components) axes.push_back(QString::fromStdString(axis));
    add(choices, QStringLiteral("%1 (%2)").arg(whole, axes.join(QStringLiteral(", "))), QStringLiteral("nodeFxPreset.") + id, false);
    add(choices, QStringLiteral("%1 %2 only").arg(whole, QString::fromStdString(component->second)),
        QStringLiteral("nodeFxPreset.") + id + QStringLiteral(".component"), true);
  }
}

void AttributeNodeBinding::openGraph() {
  if (graphs_.empty() || !node_graph_navigation()) return;
  const auto* tag = core::node_graph(editor_.session.document(), graphs_.front());
  if (!tag) return;
  auto ref = graphs_.front();
  if (!tag->instance_tag.empty()) ref = {tag->instance_owner, tag->instance_tag};
  std::optional<core::Uuid> node;
  if (const auto* source = core::graph_instance_source(editor_.session.document(), *tag))
    for (const auto& candidate : source->nodes) if (candidate.kind == K::group) { node = candidate.id; break; }
  node_graph_navigation()(ref, node);
}
} // namespace vecto::ui::windows
