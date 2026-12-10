#include "object_image_controls.hpp"

#include "attribute_help.hpp"
#include "fx_source_picker.hpp"
#include "property_reset.hpp"

#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {

ObjectImageControls::ObjectImageControls(core::EditorServices& editor, SelectionProvider selected,
                                         std::function<void()> changed, std::function<void()> previewed,
                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      selected_(std::move(selected)),
      changed_(std::move(changed)),
      previewed_(std::move(previewed)),
      failed_(std::move(failed)) {
  setObjectName("ObjectImageControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  // Source: any drawn object; empty reads the object carrying the graph.
  auto* source = make_fx_source_picker(editor_, this, "object_image.source", "Source Object",
                                       &core::EffectProperties::object_image_source,
                                       [this](const auto& properties) { apply(properties); }, false);
  bind(source, "object_image.source");
  auto* wrapper = new QWidget(this);
  auto* row = new QHBoxLayout(wrapper);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Source"), wrapper);
  caption->setBuddy(source);
  row->addWidget(caption);
  row->addWidget(source, 1);
  layout_->addWidget(wrapper);
  updates_.push_back([source](const Entries& entries) {
    const auto first = entries.front().source;
    source->setReference(first);
    source->setMixed(std::ranges::any_of(entries, [&](const auto& target) { return target.source != first; }));
  });

  // Graph Output (procedural-materials.md 5): a lower graph's output by name instead of Source.
  auto* output = new QComboBox(this);
  output->setObjectName(QStringLiteral("object_image.graph_output"));
  output->setAccessibleName(QStringLiteral("Graph Output"));
  output->setPlaceholderText(QString(QChar(0x2014)));
  bind_attribute_help(output, QStringLiteral("NodeGraphImageReadOutput"));
  {
    auto* holder = new QWidget(this);
    auto* line = new QHBoxLayout(holder);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(5);
    auto* label = new QLabel(QStringLiteral("Graph Output"), holder);
    label->setBuddy(output);
    line->addWidget(label);
    line->addWidget(output, 1);
    layout_->addWidget(holder);
  }
  updates_.push_back([this, output, wrapper](const Entries& entries) {
    const auto& first = entries.front();
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) { return target.graph_output != first.graph_output; });
    const QSignalBlocker blocker(output);
    output->clear();
    output->addItem(QStringLiteral("None (read Source)"), QString());
    for (const auto& name : core::lower_image_output_names(editor_.session.displayed_document(),
                                                           first.selection.definition, first.tag))
      output->addItem(QString::fromStdString(name), QString::fromStdString(name));
    if (!first.graph_output.empty() && output->findData(QString::fromStdString(first.graph_output)) < 0)
      output->addItem(QString::fromStdString(first.graph_output) + QStringLiteral(" (missing)"),
                      QString::fromStdString(first.graph_output));
    output->setProperty("vectoMixed", mixed);
    output->setCurrentIndex(mixed ? -1 : output->findData(QString::fromStdString(first.graph_output)));
    // Reading a graph output, the Source does not apply.
    wrapper->setEnabled(mixed || first.graph_output.empty());
  });
  connect(output, &QComboBox::activated, this, [this, output](int index) {
    if (!refreshing_ && index >= 0) set_graph_output(output->itemData(index).toString().toStdString());
  });

  using Stage = core::ObjectImageStage;
  using Channel = core::ObjectImageChannel;
  auto* stage = choice(QStringLiteral("Stage"), "object_image.stage", {QStringLiteral("Original"), QStringLiteral("Rendered")});
  updates_.push_back([stage](const Entries& entries) {
    const auto value = entries.front().settings.stage;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) { return target.settings.stage != value; });
    const QSignalBlocker blocker(stage);
    stage->setProperty("vectoMixed", mixed);
    stage->setCurrentIndex(mixed ? -1 : static_cast<int>(value));
  });
  const auto set_stage = [this](Stage value) {
    core::ObjectImagePatch patch;
    patch.stage = value;
    apply({.object_image = patch});
  };
  connect(stage, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, set_stage](int value) {
    if (!refreshing_ && value >= 0) set_stage(static_cast<Stage>(value));
  });
  bind_property_default(stage, core::ObjectImageSettings{}.stage, set_stage);

  auto* channel = choice(QStringLiteral("Channel"), "object_image.channel",
                         {QStringLiteral("RGBA"), QStringLiteral("Alpha"), QStringLiteral("Luma")});
  updates_.push_back([channel](const Entries& entries) {
    const auto value = entries.front().settings.channel;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) { return target.settings.channel != value; });
    const QSignalBlocker blocker(channel);
    channel->setProperty("vectoMixed", mixed);
    channel->setCurrentIndex(mixed ? -1 : static_cast<int>(value));
  });
  const auto set_channel = [this](Channel value) {
    core::ObjectImagePatch patch;
    patch.channel = value;
    apply({.object_image = patch});
  };
  connect(channel, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, set_channel](int value) {
    if (!refreshing_ && value >= 0) set_channel(static_cast<Channel>(value));
  });
  bind_property_default(channel, core::ObjectImageSettings{}.channel, set_channel);
  hide();
}

ObjectImageControls::~ObjectImageControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool ObjectImageControls::gestureActive() const { return static_cast<bool>(gesture_); }

void ObjectImageControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::object_image;
  setVisible(active_);
  if (active_) refresh();
}

QComboBox* ObjectImageControls::choice(const QString& label, const std::string& property, const QStringList& items) {
  auto* combo = new QComboBox(this);
  combo->addItems(items);
  combo->setAccessibleName(label);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  bind(combo, property);
  auto* wrapper = new QWidget(this);
  auto* row = new QHBoxLayout(wrapper);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(5);
  auto* caption = new QLabel(label, wrapper);
  caption->setBuddy(combo);
  row->addWidget(caption);
  row->addWidget(combo, 1);
  layout_->addWidget(wrapper);
  return combo;
}

auto ObjectImageControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::object_image)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == target; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found == entries->end() || found->type != core::EffectType::object_image) continue;
    Target value{target, found->object_image_source, found->object_image, {}, {}};
    const auto& document = editor_.session.displayed_document();
    if (const auto* graph = core::graph_effect_tag(document, target.definition, target.effect)) {
      value.tag = graph->id;
      if (const auto* node = core::graph_node(*graph, target.effect))
        value.graph_output = std::string(core::graph_lower_output_name(*node));
    }
    result.push_back(std::move(value));
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ObjectImageControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& target : targets())
    result.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, property)});
  return result;
}

void ObjectImageControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field,
                    {.animatable = true, .addresses = [this, property] { return addresses(property); }, .property = property},
                    [this] {
                      refresh();
                      changed_();
                    },
                    failed_, this);
  bind_attribute_help(field, QStringLiteral("effect.item.") + QString::fromStdString(property));
}

void ObjectImageControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Object Image", [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void ObjectImageControls::set_graph_output(const std::string& name) {
  if (refreshing_) return;
  const auto entries = targets();
  if (entries.empty()) return;
  const bool grouped = entries.size() > 1;
  if (grouped && !editor_.session.begin_transaction("Edit Object Image").ok) return;
  core::ActionResult result{true, {}};
  for (const auto& target : entries) {
    const core::NodeGraphRef ref{target.selection.definition, target.tag};
    const auto* graph = core::node_graph(editor_.session.document(), ref);
    if (!graph) continue;
    auto replacement = *graph;
    auto* node = core::graph_node(replacement, target.selection.effect);
    if (!node || node->string_values[0] == name) continue;
    node->string_values[0] = name;
    result = editor_.node_graphs.replace_node_graph(ref, std::move(replacement));
    if (!result.ok) break;
  }
  if (grouped) {
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  finish(result);
}

void ObjectImageControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void ObjectImageControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}

void ObjectImageControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& target : targets()) {
    structure.push_back(target.selection.definition.text());
    structure.push_back(target.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
