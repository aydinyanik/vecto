#include "node_graph_attribute_table.hpp"
#include "vecto/core/graph_elements.hpp"
#include <QtCore/QAbstractTableModel>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTableView>
#include <QtWidgets/QVBoxLayout>
#include <set>

namespace vecto::ui::windows {
class NodeGraphAttributeModel final : public QAbstractTableModel {
 public:
  explicit NodeGraphAttributeModel(QObject* parent) : QAbstractTableModel(parent) {}
  QString error() const { return QString::fromStdString(error_); }
  void setGeometry(core::GraphGeometryPtr geometry) {
    if (geometry == view_.geometry) return;
    beginResetModel(); geometry_error_.clear(); view_ = geometry ? core::graph_element_view(std::move(geometry), geometry_error_) : core::GraphElementView{};
    columns(); endResetModel();
  }
  void setDomain(int domain) {
    beginResetModel(); domain_ = domain == 1 ? core::GraphAttributeDomain::curve : core::GraphAttributeDomain::point;
    columns(); endResetModel();
  }
  int rowCount(const QModelIndex& parent = {}) const override {
    return parent.isValid() || !error_.empty() ? 0 : static_cast<int>(core::graph_domain_size(view_, domain_));
  }
  int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 3 + static_cast<int>(names_.size()); }
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
    if (role != Qt::DisplayRole || section < 0) return {};
    if (orientation == Qt::Vertical) return section;
    if (section < 3) return QStringList{"Index", "ID", "Position"}[section];
    return section - 3 < static_cast<int>(names_.size()) ? QString::fromStdString(names_[section - 3]) : QVariant{};
  }
  QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || index.row() >= rowCount() || index.column() >= columnCount() ||
        (role != Qt::DisplayRole && role != Qt::ToolTipRole)) return {};
    const auto row = static_cast<std::size_t>(index.row());
    const core::GraphElementContext context{view_, domain_, row};
    if (index.column() == 0) return index.row();
    const auto point = domain_ == core::GraphAttributeDomain::point ? row : view_.curves[row].point_first;
    if (index.column() == 1) return QString::fromStdString(view_.points[point].id);
    if (index.column() == 2) return QString::fromStdString(core::graph_value_text(view_.points[point].attributes.position));
    std::string error;
    const auto* value = core::graph_attribute_at(context, names_[index.column() - 3], domain_, error);
    return value ? QString::fromStdString(core::graph_value_text(core::graph_attribute_graph_value(*value))) : QString{"—"};
  }
 private:
  void columns() {
    error_ = geometry_error_; names_.clear(); if (!view_.geometry || !error_.empty()) return;
    std::set<std::string> names;
    for (const auto& member : view_.geometry->members) if (member.attributes)
      for (const auto& column : member.attributes->columns) if (column.domain == domain_) {
        names.insert(column.name);
        if (names.size() > core::kGraphAttributeColumns) { error_ = "Attribute inspection exceeds the 64-column budget."; return; }
      }
    names_.assign(names.begin(), names.end());
  }
  core::GraphElementView view_;
  core::GraphAttributeDomain domain_{core::GraphAttributeDomain::point};
  std::vector<std::string> names_;
  std::string error_;
  std::string geometry_error_;
};
NodeGraphAttributeTable::NodeGraphAttributeTable(QWidget* parent) : QWidget(parent) {
  setObjectName("nodeGraphAttributeInspector");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  auto* domain = new QComboBox(this); domain->setObjectName("nodeGraphAttributeDomain");
  domain->setAccessibleName("Attribute domain"); domain->addItems({"Point", "Curve"}); layout->addWidget(domain);
  status_ = new QLabel(this); status_->setWordWrap(true); status_->hide(); layout->addWidget(status_);
  auto* table = new QTableView(this); table->setObjectName("nodeGraphAttributeTable");
  table->setAccessibleName("Evaluated geometry attributes"); table->setAlternatingRowColors(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed); table->verticalHeader()->setDefaultSectionSize(24);
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive); table->horizontalHeader()->setDefaultSectionSize(140);
  model_ = new NodeGraphAttributeModel(table); table->setModel(model_); layout->addWidget(table);
  connect(domain, &QComboBox::currentIndexChanged, this, [this](int index) {
    model_->setDomain(index); status_->setText(model_->error()); status_->setVisible(!model_->error().isEmpty());
  });
}
void NodeGraphAttributeTable::setGeometry(const core::GraphGeometryPtr& geometry) {
  model_->setGeometry(geometry); status_->setText(model_->error()); status_->setVisible(!model_->error().isEmpty()); setVisible(bool(geometry));
}
} // namespace vecto::ui::windows
