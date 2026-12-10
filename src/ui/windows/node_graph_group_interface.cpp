#include "node_graph_group_interface.hpp"
#include "window_header.hpp"
#include "compact_appearance_color_control.hpp"
#include "../numeric_field_factory.hpp"
#include "ui_theme.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QTabWidget>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>

namespace vecto::ui::windows {
namespace {
bool editSocket(core::GraphSocketDefinition& socket, QWidget* parent, bool name_only) {
  QDialog dialog(parent); dialog.setWindowTitle("Group Socket"); dialog.setObjectName("nodeGraphSocketEditor");
  auto* body = new QVBoxLayout(&dialog); auto* form = new QFormLayout; body->addLayout(form);
  auto* name = new QLineEdit(QString::fromStdString(socket.name), &dialog); name->setObjectName("nodeGraphSocketName"); form->addRow("Name", name);
  auto* type = new QComboBox(&dialog); type->setObjectName("nodeGraphSocketType");
  for (int i = 0; i <= int(core::GraphSocketType::prototypes); ++i) type->addItem(QString::fromUtf8(core::graph_socket_type_name(core::GraphSocketType(i)).data()));
  type->setCurrentIndex(int(socket.type)); form->addRow("Type", type);
  const auto numeric = [&](const char* label, double value) {
    auto* field = ui::make_numeric_field(label, value, {.minimum=-100000, .maximum=100000, .decimals=3, .step=.1, .fine=.01, .keyboard_tracking=false}, &dialog);
    field->editor()->setDefaultValue(value); form->addRow(field); return field;
  };
  auto* x = numeric("Initial value", std::holds_alternative<double>(socket.initial) ? std::get<double>(socket.initial) : std::holds_alternative<std::int64_t>(socket.initial) ? double(std::get<std::int64_t>(socket.initial)) : 0.);
  auto* y = numeric("Initial Y", socket.initial_y);
  auto* z = numeric("Initial Z", socket.initial_z);
  auto* boolean = new QCheckBox("Initial value", &dialog); boolean->setChecked(std::get_if<bool>(&socket.initial) && std::get<bool>(socket.initial)); form->addRow(boolean);
  auto* text = new QLineEdit(&dialog); if (const auto* value = std::get_if<std::string>(&socket.initial)) text->setText(QString::fromStdString(*value));
  text->setMaxLength(core::kGraphStringLimit); form->addRow("Initial text / choice", text);
  core::Color color_value = std::get_if<core::Color>(&socket.initial) ? std::get<core::Color>(socket.initial) : core::Color{};
  core::Color color_before = color_value;
  auto* color = new CompactAppearanceColorControl("Initial color", false, {[&] { color_before = color_value; return true; }, [&](core::Color value) { color_value = value; }, [] {}, [&] { color_value = color_before; }, {}}, &dialog, color_value);
  color->setColor(color_value); form->addRow("Initial color", color);
  auto* minimum = numeric("Minimum", socket.minimum); auto* maximum = numeric("Maximum", socket.maximum);
  auto* unit = new QLineEdit(QString::fromStdString(socket.unit), &dialog); form->addRow("Unit", unit);
  auto* choices = new QLineEdit(QString::fromStdString(socket.choices), &dialog); form->addRow("Enum choices (| separated)", choices);
  auto* description = new QLineEdit(QString::fromStdString(socket.description), &dialog); form->addRow("Description", description);
  auto* hint = new QLabel("Initial values are defaults for new placements. Animate values on the group node.", &dialog); hint->setWordWrap(true); body->addWidget(hint);
  const auto visibility = [&] {
    const auto kind = core::GraphSocketType(type->currentIndex());
    const bool vector = kind == core::GraphSocketType::vector2 || kind == core::GraphSocketType::vector3;
    const bool number = kind == core::GraphSocketType::number || kind == core::GraphSocketType::integer || vector;
    x->setVisible(number); y->setVisible(vector); z->setVisible(kind == core::GraphSocketType::vector3);
    x->editor()->setDecimals(kind == core::GraphSocketType::integer ? 0 : 3);
    minimum->setVisible(number); maximum->setVisible(number);
    form->setRowVisible(boolean, kind == core::GraphSocketType::boolean);
    form->setRowVisible(text, kind == core::GraphSocketType::string || kind == core::GraphSocketType::enumeration);
    form->setRowVisible(color, kind == core::GraphSocketType::color); form->setRowVisible(choices, kind == core::GraphSocketType::enumeration);
  };
  QObject::connect(type, &QComboBox::currentIndexChanged, &dialog, visibility); visibility();
  if (name_only) {
    // A boundary socket's type and values come from the wire it stands for.
    for (QWidget* row : std::initializer_list<QWidget*>{type, x, y, z, boolean, text, color, minimum, maximum, unit, choices, description})
      form->setRowVisible(row, false);
    hint->setText("This socket stands for a wire crossing the group's boundary; only its name is edited here.");
  }
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); body->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    if (name_only) {
      if (name->text().trimmed().isEmpty()) return;
      socket.name = name->text().trimmed().toStdString(); dialog.accept(); return;
    }
    const auto kind = core::GraphSocketType(type->currentIndex());
    if (name->text().trimmed().isEmpty() || minimum->editor()->value() > maximum->editor()->value()) return;
    if (kind == core::GraphSocketType::enumeration && (choices->text().isEmpty() || !choices->text().split('|').contains(text->text()))) { text->setFocus(); return; }
    auto result = core::make_graph_socket(kind, name->text().trimmed().toStdString()); result.id = socket.id;
    result.minimum = minimum->editor()->value(); result.maximum = maximum->editor()->value();
    result.unit = unit->text().toStdString(); result.description = description->text().toStdString(); result.choices = kind == core::GraphSocketType::enumeration ? choices->text().toStdString() : "";
    const double value = std::clamp(x->editor()->value(), result.minimum, result.maximum);
    if (kind == core::GraphSocketType::number || kind == core::GraphSocketType::vector2 || kind == core::GraphSocketType::vector3) result.initial = value;
    if (kind == core::GraphSocketType::vector2 || kind == core::GraphSocketType::vector3) result.initial_y = std::clamp(y->editor()->value(), result.minimum, result.maximum);
    if (kind == core::GraphSocketType::vector3) result.initial_z = std::clamp(z->editor()->value(), result.minimum, result.maximum);
    if (kind == core::GraphSocketType::integer) result.initial = std::int64_t(std::llround(value));
    if (kind == core::GraphSocketType::boolean) result.initial = boolean->isChecked();
    if (kind == core::GraphSocketType::string || kind == core::GraphSocketType::enumeration) result.initial = text->text().toStdString();
    if (kind == core::GraphSocketType::color) result.initial = color_value;
    socket = std::move(result); dialog.accept();
  });
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  return dialog.exec() == QDialog::Accepted;
}
}
bool edit_graph_group_interface(core::NodeGraphTag& graph, QWidget* parent, bool boundary) {
  QDialog dialog(parent); dialog.setWindowTitle("Node Group Interface"); dialog.setObjectName("nodeGraphInterfaceEditor"); dialog.resize(540, 420);
  auto* layout = new QVBoxLayout(&dialog);
  auto* name = new QLineEdit(QString::fromStdString(graph.name), &dialog); name->setObjectName("nodeGraphGroupName"); name->setAccessibleName("Group definition name"); layout->addWidget(name);
  auto* tabs = new QTabWidget(&dialog); layout->addWidget(tabs, 1);
  for (bool output : {false, true}) {
    auto* page = new QWidget(tabs); auto* body = new QVBoxLayout(page); auto* list = new QListWidget(page);
    list->setObjectName(output ? "nodeGraphGroupOutputs" : "nodeGraphGroupInputs");
    body->addWidget(list, 1); auto* bar = new QHBoxLayout; body->addLayout(bar); tabs->addTab(page, output ? "Outputs" : "Inputs");
    auto* sockets = output ? &graph.group_outputs : &graph.group_inputs;
    const auto refresh = [list, sockets](int index) {
      list->clear(); for (const auto& socket : *sockets) list->addItem(QString::fromStdString(socket.name) + "  ·  " + QString::fromUtf8(core::graph_socket_type_name(socket.type).data()));
      if (!sockets->empty()) list->setCurrentRow(std::clamp(index, 0, int(sockets->size()) - 1));
    };
    const auto button = [&](const char* label, auto action) { auto* b = new QPushButton(label, page); bar->addWidget(b); QObject::connect(b, &QPushButton::clicked, &dialog, action); };
    const auto edit = [&, list, sockets, refresh] {
      const int index = list->currentRow(); if (index < 0) return;
      auto socket = (*sockets)[index]; if (editSocket(socket, &dialog, boundary)) { (*sockets)[index] = std::move(socket); refresh(index); }
    };
    // Boundary sockets follow the wires: they are added and removed by wiring, not here.
    if (!boundary) button("Add…", [&, sockets, refresh] { auto socket = core::make_graph_socket(core::GraphSocketType::number, "Value"); if (sockets->size() < 4096u && editSocket(socket, &dialog, false)) { sockets->push_back(std::move(socket)); refresh(int(sockets->size()) - 1); } });
    button(boundary ? "Rename…" : "Edit…", edit); QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, [edit](QListWidgetItem*) { edit(); });
    if (!boundary) button("Remove", [list, sockets, refresh] {
      const int i = list->currentRow(); if (i >= 0) { sockets->erase(sockets->begin() + i); refresh(i); }
    });
    for (int step : {-1, 1}) button(step < 0 ? "Up" : "Down", [list, sockets, refresh, step] { const int i = list->currentRow(), j = i + step; if (i >= 0 && j >= 0 && j < int(sockets->size())) { std::swap((*sockets)[i], (*sockets)[j]); refresh(j); } });
    refresh(0);
  }
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); layout->addWidget(buttons);
  install_scrollbar_hover_cursors(dialog);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] { if (!name->text().trimmed().isEmpty()) { graph.name = name->text().trimmed().toStdString(); dialog.accept(); } });
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  return dialog.exec() == QDialog::Accepted;
}
}
