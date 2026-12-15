#include "data_link_controls.hpp"

#include "attribute_help.hpp"
#include "data_cell_fields.hpp"
#include "data_source_ui.hpp"
#include "node_graph_group_controls.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/data_link.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {

struct ParsedLink {
  core::NodeGraphRef ref;
  core::PropertyLink link;
  core::DataLinkSettings settings;
};

std::vector<ParsedLink> parse_links(const core::Document& document, const std::vector<core::NodeGraphRef>& refs) {
  std::vector<ParsedLink> result;
  for (const auto& ref : refs) {
    const auto* tag = core::node_graph(document, ref);
    const auto link = tag ? core::property_link(document, ref.owner, *tag) : std::nullopt;
    if (!link || !link->data) continue;
    if (auto settings = core::data_link_settings(*tag, *link)) result.push_back({ref, *link, std::move(*settings)});
  }
  return result;
}

}  // namespace

DataLinkControls::DataLinkControls(core::EditorServices& editor, std::function<std::vector<core::NodeGraphRef>()> links,
                                   std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), links_(std::move(links)), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("dataLinkControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  summary_ = new QLabel(this);
  summary_->setObjectName(QStringLiteral("data.link.summary"));
  summary_->setWordWrap(true);
  summary_->setTextFormat(Qt::PlainText);
  bind_attribute_help(summary_, summary_->objectName());
  layout->addWidget(summary_);
  cell_ = new DataCellFields(editor_, this);
  cell_->changed = [this](core::GraphDataCell cell) {
    apply(editor_.data_sources.set_links(links_(), [&](core::DataLinkSettings& settings) {
      settings.source = cell.source;
      settings.column = cell.column;
      settings.key_column = cell.key_column;
    }));
  };
  layout->addWidget(cell_);
  sockets_layout_ = new QVBoxLayout;
  sockets_layout_->setContentsMargins(0, 0, 0, 0);
  layout->addLayout(sockets_layout_);
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(6);
  remap_ = new QCheckBox(QStringLiteral("Remap"), this);
  remap_->setObjectName(QStringLiteral("data.link.remap"));
  bind_attribute_help(remap_, remap_->objectName());
  connect(remap_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    apply(editor_.data_sources.set_links(links_(), [value](core::DataLinkSettings& settings) { settings.remap = value; }));
  });
  buttons->addWidget(remap_);
  buttons->addStretch(1);
  auto* disconnect = new QPushButton(QStringLiteral("Disconnect"), this);
  disconnect->setObjectName(QStringLiteral("data.link.disconnect"));
  bind_attribute_help(disconnect, disconnect->objectName());
  connect(disconnect, &QPushButton::clicked, this, [this] { apply(editor_.node_graphs.disconnect_property_links(links_())); });
  buttons->addWidget(disconnect);
  layout->addLayout(buttons);
  refresh();
}

std::vector<core::AnimationPropertyAddress> DataLinkControls::addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor_.session.document();
  for (const auto& parsed : parse_links(document, links_())) {
    const core::AnimationPropertyAddress address{parsed.ref.owner,
                                                 core::graph_parameter_property(parsed.ref.tag, parsed.link.read, field)};
    if (core::animation_base_value(document, address.owner, address.property)) result.push_back(address);
  }
  return result;
}

void DataLinkControls::apply(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty() && result.message != "Data Source link edit made no change")
    failed_(QString::fromStdString(result.message));
  changed_();
}

void DataLinkControls::refresh() {
  const auto& document = editor_.session.document();
  const auto links = parse_links(document, links_());
  if (links.empty()) {
    summary_->setText(QStringLiteral("Not a Data Source link."));
    return;
  }
  const auto& first = links.front();
  const auto* graph = core::node_graph(document, first.ref);
  const auto* node = graph ? core::graph_node(*graph, first.link.read) : nullptr;
  refreshing_ = true;
  // Where the link reads: the source, its status and the column.
  const auto* record = document.data.find(first.settings.source);
  const auto* entry = editor_.data_sources.entry(first.settings.source);
  const auto* table = entry && entry->table ? entry->table.get() : nullptr;
  auto summary = record ? data_source_name(*record) + QStringLiteral(" · ") + data_source_status(entry)
                        : QStringLiteral("No Data Source");
  if (table) summary += QStringLiteral(" · ") + (first.settings.row_by == core::DataRowMode::path
                                                              ? data_text(first.settings.path)
                                                              : data_column_text(table, first.settings.column));
  if (links.size() > 1) summary += QStringLiteral(" · %1 links").arg(links.size());
  summary_->setText(summary);
  if (node) cell_->refresh(node->data_cell);
  // Remap shows for Number targets.
  const auto target = core::data_link_target(document, first.ref.owner, first.link.target);
  const bool numeric = target && (target->kind == core::DataLinkTargetKind::number ||
                                  target->kind == core::DataLinkTargetKind::integer);
  remap_->setVisible(numeric);
  {
    const QSignalBlocker blocker(remap_);
    remap_->setChecked(first.settings.remap);
  }
  // The keyable Data Table rows: rebuilt when the node changes (a Remap rebuild replaces it).
  if (!sockets_ && node) {
    sockets_ = new NodeGraphGroupControls(editor_, *node, [this](std::string_view field) { return addresses(field); },
                                          changed_, failed_, this, true);
    sockets_layout_->addWidget(sockets_);
  }
  if (sockets_) sockets_->refresh();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
