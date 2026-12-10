#include "cryptomatte_matte_list.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "ui_icons.hpp"

#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <map>

namespace vecto::ui::windows {
namespace {

constexpr int kNameRole = Qt::UserRole;  // A leaf's full object name; empty for groups.

// One tree node: a path segment, the object it names (if any) and its children.
struct MatteNode {
  std::string label;
  std::string name;
  std::map<std::string, MatteNode> children;
};

// A chain of single children reads as one row ("Bowl" for Bowl › Bowl, "Cache.Cylinder").
void collapse(MatteNode& node) {
  for (auto& [label, child] : node.children) {
    while (child.name.empty() && child.children.size() == 1) {
      auto only = std::move(child.children.begin()->second);
      child.label = child.label == only.label ? child.label : child.label + "." + only.label;
      child.name = std::move(only.name);
      child.children = std::move(only.children);
    }
    collapse(child);
  }
}

void add_items(const MatteNode& node, QTreeWidgetItem* parent, QTreeWidget* tree) {
  for (const auto& [key, child] : node.children) {
    auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
    item->setText(0, QString::fromStdString(child.label));
    item->setData(0, kNameRole, QString::fromStdString(child.name));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    item->setCheckState(0, Qt::Unchecked);
    add_items(child, item, tree);
  }
}

// The object names under `item` (itself included).
void leaf_names(const QTreeWidgetItem* item, std::vector<std::string>& names) {
  if (const auto name = item->data(0, kNameRole).toString(); !name.isEmpty()) names.push_back(name.toStdString());
  for (int n = 0; n < item->childCount(); ++n) leaf_names(item->child(n), names);
}

}  // namespace

std::vector<std::string> cryptomatte_name_path(const std::string& name) {
  std::vector<std::string> path;
  const auto split = [&](std::string_view text, char separator) {
    std::size_t start = 0;
    while (start <= text.size()) {
      const auto end = std::min(text.find(separator, start), text.size());
      if (end > start) path.emplace_back(text.substr(start, end - start));
      start = end + 1;
    }
  };
  if (name.starts_with('/')) {
    split(name, '/');
  } else {
    // Cinema 4D/Redshift names lead with "scene.c4d:"; the file name keeps its dot.
    std::string_view rest = name;
    if (const auto colon = name.rfind(':'); colon != std::string::npos) {
      path.push_back(name.substr(0, colon));
      rest = rest.substr(colon + 1);
    }
    split(rest, '.');
  }
  if (path.empty()) path.push_back(name);
  return path;
}

CryptomatteMatteList::CryptomatteMatteList(core::EditorServices& editor, std::function<void()> changed,
                                           std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("MaskMatteBox"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 0, 4, 4);
  layout->setSpacing(4);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Matte List"), this));
  auto* tools = new QHBoxLayout;
  tools->setContentsMargins(0, 0, 0, 0);
  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("MaskMatteSearch"));
  search_->setAccessibleName(QStringLiteral("Search Mattes"));
  search_->setPlaceholderText(QStringLiteral("Search objects"));
  search_->setClearButtonEnabled(true);
  bind_attribute_help(search_, "MaskMatteSearch");
  tools->addWidget(search_, 1);
  pick_ = new QToolButton(this);
  pick_->setCheckable(true);
  set_icon_button(pick_, u"pipette", QStringLiteral("Pick objects on the canvas"), {16, 16});
  pick_->setObjectName(QStringLiteral("MaskMattePick"));
  pick_->setAccessibleName(QStringLiteral("Pick Mattes on Canvas"));
  bind_attribute_help(pick_, "MaskMattePick");
  tools->addWidget(pick_);
  layout->addLayout(tools);
  tree_ = new QTreeWidget(this);
  tree_->setObjectName(QStringLiteral("MaskMatteList"));
  tree_->setAccessibleName(QStringLiteral("Matte List"));
  tree_->setHeaderHidden(true);
  tree_->setMinimumHeight(180);
  tree_->setUniformRowHeights(true);
  // Renderer object paths are long: keep both ends readable instead of scrolling sideways.
  tree_->setTextElideMode(Qt::ElideMiddle);
  tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  tree_->header()->setStretchLastSection(true);
  bind_attribute_help(tree_, "MaskMatteList");
  layout->addWidget(tree_);
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("MaskMatteStatus"));
  status_->setWordWrap(true);
  layout->addWidget(status_);
  hide();
  // A layer still decoding appears once it lands.
  retry_ = new QTimer(this);
  retry_->setSingleShot(true);
  retry_->setInterval(400);
  connect(retry_, &QTimer::timeout, this, [this] { refresh(masks_); });
  connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
  // The pipette is Mask mode: canvas clicks pick on the layer's ID colors.
  connect(pick_, &QToolButton::clicked, this, [this](bool checked) {
    editor_.masks.set_mask_mode(checked);
    changed_();
  });
  connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int) { toggled(item); });
}

void CryptomatteMatteList::refresh(const std::vector<core::Uuid>& masks) {
  masks_ = masks;
  // Sampled at the current frame: keyed interpretations and matte lists show as they play.
  const auto& document = editor_.session.displayed_document();
  const bool cryptomatte = !masks.empty() && std::ranges::all_of(masks, [&](const core::Uuid& id) {
    const auto* mask = document.masks.find(id);
    return mask && core::effective_mask_settings(document, *mask).interpretation == core::MaskInterpretation::cryptomatte;
  });
  setVisible(cryptomatte);
  if (!cryptomatte) return;
  {
    const QSignalBlocker blocker(pick_);
    pick_->setChecked(editor_.masks.mask_mode());
  }
  const auto found = editor_.masks.cryptomatte_layer(editor_.frame.scene(), masks.front());
  const auto layer = found ? found->data : nullptr;
  if (!layer) {
    const QSignalBlocker blocker(tree_);
    tree_->clear();
    layer_.reset();
    const bool sourced = core::mask_settings_owner(document, *document.masks.find(masks.front())).source.has_value();
    status_->setText(sourced ? QStringLiteral("Loading the Cryptomatte layer…")
                             : QStringLiteral("Choose a Cryptomatte layer image of a render as the Source."));
    if (sourced) retry_->start();
    return;
  }
  if (layer != layer_) rebuild(*layer);
  layer_ = layer;
  update_checks(*layer);
  filter();
}

void CryptomatteMatteList::rebuild(const core::CryptomatteData& layer) {
  const QSignalBlocker blocker(tree_);
  tree_->clear();
  std::vector<std::string> names;
  for (const auto& [name, id] : layer.manifest) names.push_back(name);
  // A layer without a manifest lists its ids.
  if (names.empty())
    for (std::size_t n = 1; n < layer.ids.size(); ++n) names.push_back(core::cryptomatte_id_text(layer.ids[n]));
  MatteNode root;
  for (const auto& name : names) {
    auto* node = &root;
    for (const auto& segment : cryptomatte_name_path(name)) {
      auto& child = node->children[segment];
      child.label = segment;
      node = &child;
    }
    // An object that is also a group lists itself among its children.
    if (!node->children.empty()) node = &node->children[node->label];
    node->label = cryptomatte_name_path(name).back();
    node->name = name;
  }
  collapse(root);
  add_items(root, nullptr, tree_);
  tree_->expandAll();
}

void CryptomatteMatteList::update_checks(const core::CryptomatteData& layer) {
  const auto& document = editor_.session.displayed_document();
  std::vector<std::vector<std::uint32_t>> matted;
  for (const auto& id : masks_)
    matted.push_back(core::cryptomatte_ids(layer, core::mask_settings_owner(document, *document.masks.find(id)).mattes));
  int checked = 0, objects = 0;
  const QSignalBlocker blocker(tree_);
  // Leaves: checked in every selected Mask, partly when in some (wildcards and ids count).
  // Groups: checked when all their objects are, partly when some are.
  const std::function<Qt::CheckState(QTreeWidgetItem*)> visit = [&](QTreeWidgetItem* item) {
    const auto name = item->data(0, kNameRole).toString().toStdString();
    int all = 0, none = 0, total = 0;
    const auto count = [&](Qt::CheckState state) {
      ++total;
      all += state == Qt::Checked;
      none += state == Qt::Unchecked;
    };
    if (!name.empty()) {
      // A manifest entry's own id (a name may contain wildcard characters).
      const auto entry = std::ranges::lower_bound(layer.manifest, name, {}, &std::pair<std::string, std::uint32_t>::first);
      const auto id = entry != layer.manifest.end() && entry->first == name ? entry->second
          : core::parse_cryptomatte_id_text(name).value_or(core::cryptomatte_id(name));
      const auto in = std::ranges::count_if(matted, [&](const auto& ids) { return std::ranges::binary_search(ids, id); });
      const auto state = in == 0 ? Qt::Unchecked : std::size_t(in) == matted.size() ? Qt::Checked : Qt::PartiallyChecked;
      count(state);
      ++objects;
      checked += in > 0;
    }
    for (int n = 0; n < item->childCount(); ++n) count(visit(item->child(n)));
    const auto state = all == total ? Qt::Checked : none == total ? Qt::Unchecked : Qt::PartiallyChecked;
    item->setCheckState(0, state);
    return state;
  };
  for (int n = 0; n < tree_->topLevelItemCount(); ++n) visit(tree_->topLevelItem(n));
  status_->setText(QStringLiteral("%1 of %2 objects matted in %3")
      .arg(checked).arg(objects).arg(QString::fromStdString(layer.layer)));
}

void CryptomatteMatteList::filter() {
  const auto text = search_->text();
  // A row shows when it or a descendant matches; a matching group shows all of its rows.
  const std::function<bool(QTreeWidgetItem*, bool)> visit = [&](QTreeWidgetItem* item, bool shown) {
    const auto full = item->data(0, kNameRole).toString();
    const bool match = shown || text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive) ||
                       full.contains(text, Qt::CaseInsensitive);
    bool any = match;
    for (int n = 0; n < item->childCount(); ++n) any = visit(item->child(n), match && !text.isEmpty()) || any;
    item->setHidden(!any);
    return any;
  };
  for (int n = 0; n < tree_->topLevelItemCount(); ++n) visit(tree_->topLevelItem(n), false);
}

void CryptomatteMatteList::toggled(QTreeWidgetItem* item) {
  std::vector<std::string> names;
  leaf_names(item, names);
  if (names.empty()) return;
  const bool add = item->checkState(0) == Qt::Checked;
  const auto result = editor_.masks.pick_mattes(masks_, names,
      add ? core::MaskCommands::MattePick::add : core::MaskCommands::MattePick::remove);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

}  // namespace vecto::ui::windows
