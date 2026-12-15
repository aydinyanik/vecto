#include "data_link_picker.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "data_source_ui.hpp"
#include "data_source_url.hpp"
#include "data_table_view.hpp"
#include "file_browser_dialog.hpp"
#include "menu_button.hpp"
#include "../field_menu_command.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

// Path is offered for JSON sources only. The order is DataRowMode's.
const QStringList kRowBy{QStringLiteral("Index"), QStringLiteral("Key")};
const QStringList kRowByJson{QStringLiteral("Index"), QStringLiteral("Key"), QStringLiteral("Path")};

// The source the last picker used, offered first next time.
core::Uuid& last_source() {
  static core::Uuid source;
  return source;
}

QLabel* row_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(72);
  return label;
}

template <class Widget>
Widget* named(Widget* widget, const char* name) {
  widget->setObjectName(QString::fromUtf8(name));
  bind_attribute_help(widget, widget->objectName());
  return widget;
}

}  // namespace

std::vector<core::DataLinkRequest> data_link_requests(const core::Document& document,
    const std::vector<core::AnimationPropertyAddress>& addresses) {
  std::vector<core::DataLinkRequest> result;
  for (const auto& address : addresses) {
    const bool linked = std::ranges::any_of(core::graphs_writing_property(document, address.owner, address.property),
        [&](const core::NodeGraphRef& ref) {
          const auto* tag = core::node_graph(document, ref);
          return tag && core::property_link(document, ref.owner, *tag);
        });
    if (linked || !core::data_link_target(document, address.owner, address.property)) continue;
    core::DataLinkRequest request{address.owner, address.property};
    const bool seen = std::ranges::any_of(result, [&](const core::DataLinkRequest& existing) {
      return existing.owner == request.owner && existing.property == request.property;
    });
    if (!seen) result.push_back(std::move(request));
  }
  return result;
}

void show_data_link_picker(core::EditorServices& editor, std::vector<core::DataLinkRequest> targets, QWidget& anchor,
                           std::function<void()> changed, std::function<void(QString)> failed, std::function<void()> linked) {
  if (targets.empty()) return;
  static QPointer<DataLinkPicker> picker;
  if (!picker || picker->parentWidget() != anchor.window()) {
    delete picker.data();
    picker = new DataLinkPicker(editor, anchor.window());
  }
  picker->changed = std::move(changed);
  picker->failed = std::move(failed);
  picker->linked = std::move(linked);
  picker->showFor(anchor, std::move(targets));
}

void add_data_link_action(QMenu& menu, core::EditorServices& editor, std::vector<core::DataLinkRequest> targets,
                          QWidget* field, bool enabled, std::function<void()> changed, std::function<void(QString)> failed,
                          std::function<void()> linked) {
  if (targets.empty() || !field) return;
  menu.setToolTipsVisible(true);
  auto* action = menu.addAction(QStringLiteral("Link to Data Source…"));
  action->setObjectName(QStringLiteral("data.link.menu"));
  action->setToolTip(attribute_action_tooltip(action->objectName()));
  action->setEnabled(enabled);
  const QPointer<QWidget> anchor(field);
  QObject::connect(action, &QAction::triggered, field, [&editor, targets = std::move(targets), anchor, changed, failed, linked] {
    // After the menu closes: the picker is a flyout in the field's window.
    QTimer::singleShot(0, anchor, [&editor, targets, anchor, changed, failed, linked] {
      if (!anchor || !anchor->isVisible()) return;
      show_data_link_picker(editor, targets, *anchor, changed, failed, linked);
    });
  });
}

DataLinkPicker::DataLinkPicker(core::EditorServices& editor, QWidget* parent)
    : QFrame(parent, Qt::Tool | Qt::FramelessWindowHint), editor_(editor) {
  setObjectName(QStringLiteral("dataLinkPicker"));
  setAccessibleName(QStringLiteral("Link to Data Source"));
  setAttribute(Qt::WA_NoMousePropagation);
  setFocusPolicy(Qt::StrongFocus);
  // A frameless tool window above the application window, like the reference preview: the
  // canvas and the timeline are native windows that would draw over a child widget.
  setWindowTitle(QStringLiteral("Link to Data Source"));
  setStyleSheet(QStringLiteral("#dataLinkPicker{background:#20211E;border:1px solid #41433D;border-radius:10px;}"
                               "#dataLinkPicker QLabel{background:transparent;}"));
  qApp->installEventFilter(this);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 10, 10, 10);
  layout->setSpacing(6);
  auto* title = new QLabel(QStringLiteral("Link to Data Source"), this);
  title->setStyleSheet(QStringLiteral("font-weight:600;"));
  layout->addWidget(title);

  auto* grid = new QGridLayout;
  grid->setHorizontalSpacing(6);
  grid->setVerticalSpacing(6);
  source_ = named(new MenuButton(this), "data.link.source");
  source_->setAccessibleName(QStringLiteral("Data Source"));
  browse_ = named(new QPushButton(QStringLiteral("Browse…"), this), "data.link.browse");
  connect(browse_, &QPushButton::clicked, this, [this] { browse(); });
  paste_ = named(new QPushButton(QStringLiteral("Paste URL…"), this), "data.link.paste_url");
  connect(paste_, &QPushButton::clicked, this, [this] { paste_url(); });
  auto* source_row = new QHBoxLayout;
  source_row->setSpacing(6);
  source_row->addWidget(source_, 1);
  source_row->addWidget(browse_);
  source_row->addWidget(paste_);
  grid->addWidget(row_label(QStringLiteral("Source"), this), 0, 0);
  grid->addLayout(source_row, 0, 1);
  summary_ = named(new QLabel(this), "data.link.summary");
  summary_->setTextFormat(Qt::PlainText);
  grid->addWidget(summary_, 1, 1);
  column_ = named(new MenuButton(this), "data.link.column");
  column_->setAccessibleName(QStringLiteral("Column Title"));
  column_label_ = row_label(QStringLiteral("Column Title"), this);
  grid->addWidget(column_label_, 2, 0);
  grid->addWidget(column_, 2, 1);
  row_by_ = named(new MenuButton(this), "data.link.row_by");
  row_by_->setAccessibleName(QStringLiteral("Row by"));
  grid->addWidget(row_label(QStringLiteral("Row by"), this), 3, 0);
  grid->addWidget(row_by_, 3, 1);

  ui::NumericFieldSpec spec;
  spec.object_name = QStringLiteral("data.link.row");
  spec.accessible_name = QStringLiteral("Row Index");
  spec.minimum = 0;
  spec.maximum = core::kDataTableRowIndexMaximum;
  spec.decimals = 0;
  spec.step = 1;
  row_ = ui::make_numeric_field(QStringLiteral("Row Index"), 0, spec, this);
  bind_attribute_help(row_->editor(), QStringLiteral("data.link.row"));
  connect(row_->editor(), &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_) return;
    settings_.row = std::max(0.0, std::round(value));
    refresh();
  });
  row_label_ = row_label(QStringLiteral("Row Index"), this);
  grid->addWidget(row_label_, 4, 0);
  grid->addWidget(row_, 4, 1);

  key_row_ = new QWidget(this);
  auto* key_layout = new QHBoxLayout(key_row_);
  key_layout->setContentsMargins(0, 0, 0, 0);
  key_layout->setSpacing(6);
  key_column_ = named(new MenuButton(key_row_), "data.link.key_column");
  key_column_->setAccessibleName(QStringLiteral("Key Column"));
  key_ = named(new QLineEdit(key_row_), "data.link.key");
  key_->setAccessibleName(QStringLiteral("Key"));
  key_->setPlaceholderText(QStringLiteral("Key"));
  connect(key_, &QLineEdit::textEdited, this, [this](const QString& text) {
    settings_.key = text.toUtf8().toStdString();
    refresh();
  });
  key_layout->addWidget(key_column_, 1);
  key_layout->addWidget(key_, 1);
  key_label_ = row_label(QStringLiteral("Key Column"), this);
  grid->addWidget(key_label_, 5, 0);
  grid->addWidget(key_row_, 5, 1);
  path_ = named(new QLineEdit(this), "data.link.path");
  path_->setAccessibleName(QStringLiteral("Path"));
  path_->setPlaceholderText(QStringLiteral("match.home.score"));
  connect(path_, &QLineEdit::textEdited, this, [this](const QString& text) {
    settings_.path = text.trimmed().toUtf8().toStdString();
    refresh();
  });
  path_label_ = row_label(QStringLiteral("Path"), this);
  grid->addWidget(path_label_, 6, 0);
  grid->addWidget(path_, 6, 1);
  grid->setColumnStretch(1, 1);
  layout->addLayout(grid);

  warning_ = named(new QLabel(this), "data.link.warning");
  warning_->setWordWrap(true);
  warning_->setTextFormat(Qt::PlainText);
  layout->addWidget(warning_);

  table_ = new DataTableView(this);
  bind_attribute_help(table_, QStringLiteral("data.link.preview"));
  table_->setMinimumHeight(180);
  table_->cellClicked = [this](std::size_t row, std::size_t column) { pick_cell(row, column); };
  table_->columnClicked = [this](std::size_t column) {
    if (settings_.row_by == core::DataRowMode::path) return;
    if (const auto* data = table()) {
      settings_.column = data_column_of(*data, column);
      refresh();
    }
  };
  layout->addWidget(table_, 1);

  auto* options = new QHBoxLayout;
  options->setSpacing(10);
  remap_ = named(new QCheckBox(QStringLiteral("Remap"), this), "data.link.remap");
  connect(remap_, &QCheckBox::toggled, this, [this](bool value) { settings_.remap = value; });
  per_object_ = named(new QCheckBox(QStringLiteral("One row per object"), this), "data.link.per_object");
  // Off (9.8): each clone reads its own row through a Data Source Field instead of a fixed link.
  fixed_row_ = named(new QCheckBox(QStringLiteral("Fixed Row"), this), "data.link.fixed_row");
  fixed_row_->setChecked(true);
  connect(fixed_row_, &QCheckBox::toggled, this, [this] { refresh(); });
  options->addWidget(fixed_row_);
  options->addWidget(remap_);
  options->addWidget(per_object_);
  options->addStretch(1);
  layout->addLayout(options);

  status_ = new QLabel(this);
  status_->setWordWrap(true);
  status_->setTextFormat(Qt::PlainText);
  status_->hide();
  layout->addWidget(status_);

  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(6);
  buttons->addStretch(1);
  auto* cancel = named(new QPushButton(QStringLiteral("Cancel"), this), "data.link.cancel");
  connect(cancel, &QPushButton::clicked, this, &QWidget::hide);
  link_ = named(new QPushButton(QStringLiteral("Link"), this), "data.link.commit");
  link_->setDefault(true);
  connect(link_, &QPushButton::clicked, this, [this] { link(); });
  buttons->addWidget(cancel);
  buttons->addWidget(link_);
  layout->addLayout(buttons);
  setMinimumWidth(440);
  hide();
}

DataLinkPicker::~DataLinkPicker() { qApp->removeEventFilter(this); }

const core::DataTable* DataLinkPicker::table() const {
  const auto* entry = editor_.data_sources.entry(settings_.source);
  return entry && entry->table ? entry->table.get() : nullptr;
}

const std::shared_ptr<const core::DataTable>& DataLinkPicker::values() {
  const auto* entry = editor_.data_sources.entry(settings_.source);
  const auto current = entry ? entry->table : nullptr;
  if (current == values_of_) return values_;
  values_of_ = current;
  values_.reset();
  if (!current || !current->json()) return values_;
  std::vector<std::vector<std::string>> records{{"Path", "Value"}};
  for (auto& value : core::data_json_values(*current->json()))
    records.push_back({std::move(value.path), std::move(value.text)});
  values_ = std::make_shared<const core::DataTable>(std::move(records), true);
  return values_;
}

void DataLinkPicker::showFor(QWidget& anchor, std::vector<core::DataLinkRequest> targets) {
  targets_ = std::move(targets);
  const auto& document = editor_.session.document();
  if (const auto target = targets_.empty() ? std::nullopt
                                           : core::data_link_target(document, targets_.front().owner, targets_.front().property))
    kind_ = target->kind;
  settings_ = {};
  fixed_row_->setChecked(true);
  settings_.source = document.data.find(last_source()) ? last_source() : core::Uuid{};
  if (settings_.source.empty() && !document.data.sources().empty()) settings_.source = document.data.sources().front().id;
  if (const auto* data = table(); data && data->column_count()) settings_.column = data_column_of(*data, 0);
  std::vector<core::Uuid> owners;
  for (const auto& target : targets_)
    if (std::ranges::find(owners, target.owner) == owners.end()) owners.push_back(target.owner);
  per_object_->setVisible(owners.size() > 1);
  {
    const QSignalBlocker per_object(per_object_);
    per_object_->setChecked(false);
  }
  const bool number = kind_ == core::DataLinkTargetKind::number || kind_ == core::DataLinkTargetKind::integer;
  remap_->setVisible(number);
  {
    const QSignalBlocker remap(remap_);
    remap_->setChecked(false);
  }
  status_->hide();
  refresh();
  place(anchor);
}

void DataLinkPicker::place(QWidget& anchor) {
  auto* window = parentWidget();
  if (!window) return;
  adjustSize();
  resize(std::max(width(), minimumWidth()), std::min(sizeHint().height() + 120, std::max(360, window->height() - 16)));
  const auto anchor_rect = QRect(anchor.mapTo(window, QPoint{}), anchor.size());
  auto area = window->rect().adjusted(8, 8, -8, -8);
  auto at = QPoint{anchor_rect.left(), anchor_rect.bottom() + 4};
  // Like the Node FX flyout: inside the canvas, at the edge facing the anchor's panel.
  if (auto* viewport = window->findChild<QWidget*>(QStringLiteral("workspaceViewport")); viewport && viewport->isVisible()) {
    const auto canvas = QRect(viewport->mapTo(window, QPoint{}), viewport->size()).adjusted(8, 8, -8, -8);
    if (!canvas.contains(anchor_rect.center())) {
      area = canvas;
      at = {anchor_rect.center().x() > canvas.center().x() ? canvas.right() - width() : canvas.left(), anchor_rect.top()};
    }
  }
  at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - width())));
  at.setY(std::clamp(at.y(), area.top(), std::max(area.top(), area.bottom() - height())));
  move(window->mapToGlobal(at));
  show();
  raise();
  activateWindow();
  setFocus(Qt::OtherFocusReason);
}

void DataLinkPicker::refresh() {
  refreshing_ = true;
  const auto& document = editor_.session.document();
  const auto& store = editor_.data_sources.store();
  fill_data_source_menu(*source_, document, store, settings_.source, false, [this](core::Uuid source) {
    if (source == settings_.source) return;
    settings_.source = source;
    settings_.column = {};
    settings_.key_column = {};
    if (const auto* data = table(); data && data->column_count()) settings_.column = data_column_of(*data, 0);
    refresh();
  });
  if (document.data.sources().empty()) source_->setText(QStringLiteral("No Data Sources — Browse…"));
  const auto* entry = editor_.data_sources.entry(settings_.source);
  const auto* data = table();
  summary_->setText(settings_.source.empty() ? QString{}
                                             : data_source_size(entry) + QStringLiteral(" · ") + data_source_status(entry));
  fill_data_column_menu(*column_, data, settings_.column, false, [this](core::GraphDataColumn column) {
    settings_.column = std::move(column);
    refresh();
  });
  const bool json = data && data->json();
  if (!json && settings_.row_by == core::DataRowMode::path) settings_.row_by = core::DataRowMode::index;
  const bool key = settings_.row_by == core::DataRowMode::key;
  const bool by_path = settings_.row_by == core::DataRowMode::path;
  fill_choice_menu(*row_by_, json ? kRowByJson : kRowBy, static_cast<int>(settings_.row_by), {}, [this](int index) {
    settings_.row_by = static_cast<core::DataRowMode>(index);
    refresh();
  });
  column_label_->setVisible(!by_path);
  column_->setVisible(!by_path);
  path_label_->setVisible(by_path);
  path_->setVisible(by_path);
  if (path_->text().trimmed().toUtf8().toStdString() != settings_.path) path_->setText(data_text(settings_.path));
  row_->setVisible(!key && !by_path);
  row_label_->setVisible(!key && !by_path);
  key_row_->setVisible(key);
  key_label_->setVisible(key);
  {
    const QSignalBlocker blocker(row_->editor());
    row_->editor()->setValue(settings_.row);
  }
  fill_data_column_menu(*key_column_, data, settings_.key_column, false, [this](core::GraphDataColumn column) {
    settings_.key_column = std::move(column);
    refresh();
  });
  if (key_->text().toUtf8().toStdString() != settings_.key) key_->setText(QString::fromStdString(settings_.key));
  per_object_->setText(key || by_path ? QStringLiteral("One row per object (Row by Index only)") : QStringLiteral("One row per object"));
  const bool per_clone = !fixed_row_->isChecked();
  per_object_->setEnabled(!key && !by_path && !per_clone);
  remap_->setEnabled(!per_clone);
  fixed_row_->setEnabled(!key && !by_path);
  if ((key || by_path) && per_clone) fixed_row_->setChecked(true);

  // Where the link reads, and the warnings a reader should see before linking.
  const auto column = data ? data_column_position(*data, settings_.column) : std::nullopt;
  std::optional<std::size_t> row;
  QString warning;
  if (by_path) {
    const auto found = data->json()->find(settings_.path);
    if (settings_.path.empty()) warning = QStringLiteral("Click a value below, or type its Path.");
    else if (!core::valid_data_json_path(settings_.path))
      warning = QStringLiteral("Path is written like match.home.score or goals[0].player.");
    else if (!found) warning = QStringLiteral("The data has nothing at this Path; the field keeps its own value.");
    if (const auto& shown = values(); shown) row = shown->find_key(0, settings_.path).row;
  } else if (data && !key) {
    row = static_cast<std::size_t>(settings_.row);
    if (*row >= data->row_count())
      warning = QStringLiteral("Row Index %1 is past the last row (%2); the field keeps its own value.")
                    .arg(*row)
                    .arg(data->row_count() == 0 ? 0 : data->row_count() - 1);
  } else if (data && key) {
    const auto key_column = data_column_position(*data, settings_.key_column);
    if (!key_column) {
      warning = QStringLiteral("Choose the Key Column whose value finds the row.");
    } else if (!settings_.key.empty()) {
      const auto match = data->find_key(*key_column, settings_.key);
      row = match.row;
      if (!match.row) warning = QStringLiteral("No row has this Key; the field keeps its own value.");
      else if (match.duplicate)
        warning = QStringLiteral("Several rows have this Key; the first one (Row Index %1) is used.").arg(*match.row);
    }
  }
  if (per_clone && warning.isEmpty())
    warning = QStringLiteral("Each clone reads its own row, starting at Row Index, through a new Data Source Field.");
  if (!data && !settings_.source.empty()) warning = data_source_status_line(entry);
  warning_->setText(warning);
  warning_->setVisible(!warning.isEmpty());
  if (by_path) {
    table_->setTable(values());
    table_->horizontalHeader()->resizeSection(0, 220);  // Paths are longer than cells and differ at the end.
    table_->showCell(row ? std::optional<std::size_t>(1) : std::nullopt, row);
  } else {
    table_->setTable(entry ? entry->table : nullptr);
    table_->horizontalHeader()->resizeSection(0, table_->horizontalHeader()->defaultSectionSize());
    table_->showCell(column, row);
  }
  if (by_path) link_->setEnabled(!targets_.empty() && !settings_.path.empty() && core::valid_data_json_path(settings_.path));
  else link_->setEnabled(!targets_.empty() && data && column && (!key || (data_column_position(*data, settings_.key_column))));
  refreshing_ = false;
}

void DataLinkPicker::pick_cell(std::size_t row, std::size_t column) {
  const auto* data = table();
  if (!data) return;
  if (settings_.row_by == core::DataRowMode::path) {
    if (const auto& shown = values(); shown) settings_.path = std::string(shown->cell(row, 0));
    refresh();
    return;
  }
  settings_.column = data_column_of(*data, column);
  if (settings_.row_by == core::DataRowMode::key) {
    // Row by Key: the clicked row's Key Column value becomes the Key.
    if (const auto key_column = data_column_position(*data, settings_.key_column))
      settings_.key = std::string(data->cell(row, *key_column));
  } else {
    settings_.row = static_cast<double>(row);
  }
  refresh();
}

void DataLinkPicker::browse() {
  const auto folder = editor_.references.document_path().empty()
      ? QString{}
      : QString::fromStdString(core::reference_utf8_path(editor_.references.document_path().parent_path()));
  const auto file = run_file_browser(window(), {.mode = FileBrowserMode::open, .title = QStringLiteral("Link to data file"),
                                                .filters = QStringLiteral("Data files (*.csv *.tsv *.json *.txt);;All files (*)"),
                                                .current_path = folder});
  if (file.isEmpty()) return;
  // An existing source with the same path is reused (deduplicated by resolved path).
  core::Uuid created;
  const auto result = editor_.data_sources.add_file(file.toUtf8().toStdString(), &created);
  if (!result.ok) {
    status_->setText(QString::fromStdString(result.message));
    status_->show();
    return;
  }
  use_source(created);
}

void DataLinkPicker::paste_url() {
  const auto text = prompt_data_url(window(), QStringLiteral("Link to Data URL"));
  if (!text) return;
  status_->setText(QStringLiteral("Reading the address…"));
  status_->show();
  add_data_url(this, editor_, *text, [this](const core::ActionResult& result, const core::Uuid& created) {
    if (!result.ok) {
      status_->setText(QString::fromStdString(result.message));
      status_->show();
      return;
    }
    use_source(created);
  });
}

void DataLinkPicker::use_source(const core::Uuid& created) {
  status_->hide();
  settings_.source = created;
  settings_.column = {};
  settings_.key_column = {};
  if (const auto* data = table(); data && data->column_count()) settings_.column = data_column_of(*data, 0);
  if (changed) changed();
  if (!isVisible()) return;
  refresh();
  raise();
}

void DataLinkPicker::link() {
  if (targets_.empty()) return;
  if (!fixed_row_->isChecked()) {
    const auto result = editor_.data_sources.link_per_clone(targets_, settings_);
    if (!result.ok) {
      status_->setText(QString::fromStdString(result.message));
      status_->show();
      if (failed) failed(QString::fromStdString(result.message));
      return;
    }
    last_source() = settings_.source;
    hide();
    if (changed) changed();
    if (linked) linked();
    return;
  }
  const auto rows = per_object_->isVisible() && per_object_->isChecked() && settings_.row_by == core::DataRowMode::index
      ? core::DataLinkRows::one_per_object
      : core::DataLinkRows::same;
  const auto result = editor_.data_sources.link(targets_, settings_, rows);
  if (!result.ok) {
    status_->setText(QString::fromStdString(result.message));
    status_->show();
    if (failed) failed(QString::fromStdString(result.message));
    return;
  }
  last_source() = settings_.source;
  hide();
  if (changed) changed();
  if (linked) linked();
}

void DataLinkPicker::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) {
    hide();
    event->accept();
    return;
  }
  if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && link_->isEnabled() &&
      !qobject_cast<QLineEdit*>(focusWidget())) {
    link();
    event->accept();
    return;
  }
  QFrame::keyPressEvent(event);
}

bool DataLinkPicker::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (!isVisible() || (type != QEvent::MouseButtonPress && type != QEvent::TabletPress)) return QFrame::eventFilter(watched, event);
  auto* target = qobject_cast<QWidget*>(watched);
  if (!target) return QFrame::eventFilter(watched, event);
  // Menus, the file browser and other windows keep the picker; a press in the application window closes it.
  const bool keep = target == this || isAncestorOf(target) || !parentWidget() || target->window() != parentWidget()->window();
  if (!keep) hide();
  return QFrame::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
