#include "property_link_controls.hpp"

#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/action_result.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {

namespace {
QLabel* row_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(56);
  return label;
}
}  // namespace

PropertyLinkControls::PropertyLinkControls(core::EditorServices& editor,
    std::function<std::vector<core::NodeGraphRef>()> links, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), links_(std::move(links)), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("propertyLinkControls"));
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(6); grid->setVerticalSpacing(6);
  source_ = new ObjectReferencePicker({
      [this](std::optional<core::Uuid> source) { apply(editor_.node_graphs.set_link_source(links_(), std::move(source))); },
      [this](const core::Uuid& object) { return QString::fromStdString(std::string(editor_.session.document().name_of(object))); }}, this);
  source_->setObjectName(QStringLiteral("propertyLinkSource"));
  source_->setLabels(QStringLiteral("Source"), QStringLiteral("Drop or pick an object"),
      QStringLiteral("Drop an Object Manager row here, or pick the driving object"), QStringLiteral("Clear the source"));
  grid->addWidget(row_label(QStringLiteral("Source"), this), 0, 0);
  grid->addWidget(source_, 0, 1);
  property_ = new QComboBox(this);
  property_->setObjectName(QStringLiteral("propertyLinkSourceProperty"));
  property_->setToolTip(QStringLiteral("The source property that drives this one"));
  connect(property_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_) apply(editor_.node_graphs.set_link_source_property(links_(), property_->itemData(index).toString().toStdString()));
  });
  grid->addWidget(row_label(QStringLiteral("Property"), this), 1, 0);
  grid->addWidget(property_, 1, 1);
  mode_ = new QComboBox(this);
  mode_->setObjectName(QStringLiteral("propertyLinkMode"));
  mode_->setToolTip(QStringLiteral("Replace the property with the mapped source, or add it to / multiply it with the "
                                   "property's own value (the writer below this one in the stack, or its animation)"));
  for (const auto mode : {core::PropertyLinkMode::replace, core::PropertyLinkMode::add, core::PropertyLinkMode::multiply}) {
    const auto name = core::property_link_mode_name(mode);
    mode_->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), static_cast<int>(mode));
  }
  connect(mode_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_) apply(editor_.node_graphs.set_link_mode(links_(), static_cast<core::PropertyLinkMode>(mode_->itemData(index).toInt())));
  });
  auto* mode_label = row_label(QStringLiteral("Mode"), this);
  grid->addWidget(mode_label, 2, 0);
  grid->addWidget(mode_, 2, 1);
  mode_row_ = mode_label;
  active_ = new MixedStateCheckBox(QStringLiteral("Active"), this, true);
  active_->setObjectName(QStringLiteral("propertyLinkActive"));
  active_->setToolTip(QStringLiteral("Turn off to override the link with the property's own value. Keyable."));
  active_key_ = component_key(editor_, QStringLiteral("Link Active"), [this] { return enabled_addresses(); },
      [this] { changed_(); }, failed_, this, active_);
  active_key_->hide();
  connect(active_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply(editor_.node_graphs.edit_graph_values(enabled_addresses(), value));
  });
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(6);
  buttons->addWidget(active_, 1);
  reset_ = new QPushButton(QStringLiteral("Reset Offset"), this);
  reset_->setObjectName(QStringLiteral("propertyLinkResetOffset"));
  reset_->setToolTip(QStringLiteral("Set the Output range to the Input range, so the property follows the source exactly"));
  connect(reset_, &QPushButton::clicked, this, [this] { apply(editor_.node_graphs.reset_link_offsets(links_())); });
  buttons->addWidget(reset_);
  auto* disconnect = new QPushButton(QStringLiteral("Disconnect"), this);
  disconnect->setObjectName(QStringLiteral("propertyLinkDisconnect"));
  disconnect->setToolTip(QStringLiteral("Remove the link; the property returns to its own value"));
  connect(disconnect, &QPushButton::clicked, this, [this] { apply(editor_.node_graphs.disconnect_property_links(links_())); });
  buttons->addWidget(disconnect);
  grid->addLayout(buttons, 3, 0, 1, 2);
  grid->setColumnStretch(1, 1);
  refresh();
}

std::vector<core::AnimationPropertyAddress> PropertyLinkControls::enabled_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& ref : links_()) result.push_back({ref.owner, core::graph_enabled_property(ref.tag)});
  return result;
}

void PropertyLinkControls::apply(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
  changed_();
}

void PropertyLinkControls::refresh() {
  const auto& document = editor_.session.document();
  const auto links = links_();
  std::optional<core::PropertyLink> link;
  std::optional<core::GraphWriteProperty> target;
  bool mixed_source{}, mixed_property{}, mixed_mode{};
  for (const auto& ref : links) {
    const auto* tag = core::node_graph(document, ref);
    const auto parsed = tag ? core::property_link(document, ref.owner, *tag) : std::nullopt;
    if (!parsed) continue;
    if (!link) {
      link = parsed;
      target = core::property_link_target(document, ref.owner, parsed->target);
      continue;
    }
    mixed_source |= parsed->source != link->source;
    mixed_property |= parsed->source_property != link->source_property;
    mixed_mode |= parsed->mode != link->mode;
  }
  refreshing_ = true;
  source_->setReference(link ? link->source : std::nullopt);
  source_->setMixed(mixed_source);
  // The first link's compatible source properties; a multi-edit applies where each accepts it.
  std::vector<core::PropertyLinkSource> sources;
  if (link && link->source && target) sources = core::property_link_sources(document, links.front().owner, *target, *link->source);
  QStringList items;
  for (const auto& source : sources) items.push_back(QString::fromStdString(source.id));
  QStringList current;
  for (int i = 0; i < property_->count(); ++i) current.push_back(property_->itemData(i).toString());
  if (items != current) {
    property_->clear();
    for (const auto& source : sources) property_->addItem(QString::fromStdString(source.label), QString::fromStdString(source.id));
  }
  property_->setCurrentIndex(mixed_property || !link ? -1 : property_->findData(QString::fromStdString(link->source_property)));
  property_->setPlaceholderText(mixed_property ? QStringLiteral("Mixed") : QStringLiteral("Pick a source first"));
  property_->setEnabled(!sources.empty());
  const bool numeric = target && core::property_link_numeric(*target);
  mode_->setVisible(numeric); mode_row_->setVisible(numeric);
  mode_->setCurrentIndex(mixed_mode || !link ? -1 : mode_->findData(static_cast<int>(link->mode)));
  mode_->setPlaceholderText(QStringLiteral("Mixed"));
  reset_->setVisible(numeric);
  reset_->setEnabled(link && link->source);
  // The Active switch shows the sampled (keyed) state at the current frame.
  const auto& displayed = editor_.session.displayed_document();
  std::optional<bool> active;
  bool mixed_active{};
  for (const auto& ref : links)
    if (const auto* tag = core::node_graph(displayed, ref)) {
      if (active && *active != tag->enabled) mixed_active = true;
      active = tag->enabled;
    }
  active_->setCheckState(mixed_active ? Qt::PartiallyChecked : active.value_or(true) ? Qt::Checked : Qt::Unchecked);
  active_key_->refresh();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
