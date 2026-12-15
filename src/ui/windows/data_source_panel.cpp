#include "data_source_panel.hpp"

#include "attribute_help.hpp"
#include "data_source_ui.hpp"
#include "data_table_view.hpp"
#include "file_browser_dialog.hpp"
#include "menu_button.hpp"
#include "reference_path_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/data_image_files.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <span>

namespace vecto::ui::windows {
namespace {

const QStringList kDelimiters{QStringLiteral("Comma"), QStringLiteral("Semicolon"), QStringLiteral("Tab"),
                              QStringLiteral("Pipe")};
const QStringList kEncodings{QStringLiteral("UTF-8"), QStringLiteral("UTF-16 LE"), QStringLiteral("UTF-16 BE"),
                             QStringLiteral("Windows-1252")};
const QStringList kDecimals{QStringLiteral("Point (1.5)"), QStringLiteral("Comma (1,5)")};
const QStringList kReloadModes{QStringLiteral("Manual"), QStringLiteral("Always On")};

// Detection reads the start of the data only, like the parser's detection (4.4).
constexpr std::size_t kDetectBytes = 64 * 1024;

QLabel* option_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(64);
  return label;
}

MenuButton* option_menu(const char* name, const QString& accessible, QWidget* parent) {
  auto* button = new MenuButton(parent);
  button->setObjectName(QString::fromUtf8(name));
  button->setAccessibleName(accessible);
  button->setFocusPolicy(Qt::StrongFocus);
  bind_attribute_help(button, button->objectName());
  return button;
}

}  // namespace

DataSourcePanel::DataSourcePanel(core::EditorServices& editor, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("dataSourcePanel"));
  setAttribute(Qt::WA_StyledBackground, false);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 0);
  layout->setSpacing(6);

  auto* options = new QGridLayout;
  options->setHorizontalSpacing(6);
  options->setVerticalSpacing(6);
  header_ = new QCheckBox(QStringLiteral("First row is header"), this);
  header_->setObjectName(QStringLiteral("data.option.header"));
  bind_attribute_help(header_, header_->objectName());
  connect(header_, &QCheckBox::clicked, this, [this](bool value) {
    core::DataSourceEdit change;
    change.header = value;
    edit(change);
  });
  // Row 0 keeps its right side free: the preview popup's close button sits there.
  options->addWidget(header_, 0, 0, 1, 2);

  delimiter_ = option_menu("data.option.delimiter", QStringLiteral("Delimiter"), this);
  encoding_ = option_menu("data.option.encoding", QStringLiteral("Encoding"), this);
  decimal_ = option_menu("data.option.decimal", QStringLiteral("Decimal"), this);
  mode_ = option_menu("data.option.reload_mode", QStringLiteral("Reload mode"), this);
  auto* delimiter_label = option_label(QStringLiteral("Delimiter"), this);
  auto* encoding_label = option_label(QStringLiteral("Encoding"), this);
  auto* decimal_label = option_label(QStringLiteral("Decimal"), this);
  options->addWidget(delimiter_label, 1, 0);
  options->addWidget(delimiter_, 1, 1);
  options->addWidget(encoding_label, 1, 2);
  options->addWidget(encoding_, 1, 3);
  options->addWidget(decimal_label, 2, 0);
  options->addWidget(decimal_, 2, 1);
  text_options_ = {delimiter_label, delimiter_, encoding_label, encoding_, decimal_label, decimal_};
  records_ = option_menu("data.option.records", QStringLiteral("Records"), this);
  records_label_ = option_label(QStringLiteral("Records"), this);
  options->addWidget(records_label_, 1, 0);
  options->addWidget(records_, 1, 1, 1, 3);
  options->addWidget(option_label(QStringLiteral("Reload"), this), 2, 2);
  auto* reload_row = new QHBoxLayout;
  reload_row->setSpacing(6);
  reload_row->addWidget(mode_, 1);
  reload_button_ = new QPushButton(QStringLiteral("Reload"), this);
  reload_button_->setObjectName(QStringLiteral("data.reload"));
  bind_attribute_help(reload_button_, reload_button_->objectName());
  connect(reload_button_, &QPushButton::clicked, this, [this] {
    if (reload) reload(source_);
  });
  reload_row->addWidget(reload_button_);
  hold_ = new QCheckBox(QStringLiteral("Hold"), this);
  hold_->setObjectName(QStringLiteral("data.hold"));
  bind_attribute_help(hold_, hold_->objectName());
  connect(hold_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    const auto result = editor_.data_sources.hold(source_, value);
    if (changed_) changed_();
    refresh();
    if (!result.ok) status_->setText(data_text(result.message));
  });
  reload_row->addWidget(hold_);
  options->addLayout(reload_row, 2, 3);

  // URL sources with Always On poll every this many seconds (4.2; 30 s by default, 10 s at least, Google Sheets 30 s at least).
  ui::NumericFieldSpec poll_spec;
  poll_spec.object_name = QStringLiteral("data.option.poll_seconds");
  poll_spec.accessible_name = QStringLiteral("Poll every");
  poll_spec.minimum = core::kDataSourcePollMinimum;
  poll_spec.maximum = core::kDataSourcePollMaximum;
  poll_spec.decimals = 0;
  poll_spec.step = 1;
  poll_spec.suffix = QStringLiteral(" s");
  poll_ = ui::make_numeric_field(QStringLiteral("Poll every"), core::kDataSourcePollDefault, poll_spec, this);
  bind_attribute_help(poll_->editor(), poll_spec.object_name);
  const auto commit_poll = [this] {
    const auto* record = editor_.session.document().data.find(source_);
    if (refreshing_ || !record || std::abs(record->poll_seconds - poll_->editor()->value()) < 1e-9) return;
    core::DataSourceEdit change;
    change.poll_seconds = poll_->editor()->value();
    edit(change);
  };
  connect(poll_->editor(), &QDoubleSpinBox::editingFinished, this, commit_poll);
  poll_->editor()->setStepFinishedCallback(commit_poll);
  poll_label_ = option_label(QStringLiteral("Poll every"), this);
  options->addWidget(poll_label_, 3, 2);
  options->addWidget(poll_, 3, 3);
  options->addWidget(option_label(QStringLiteral("Files Folder"), this), 4, 0);
  auto* folder_row = new QHBoxLayout;
  folder_row->setSpacing(6);
  files_folder_ = new ReferencePathEdit(this);
  files_folder_->setObjectName(QStringLiteral("data.option.files_folder"));
  files_folder_->setAccessibleName(QStringLiteral("Files Folder"));
  bind_attribute_help(files_folder_, files_folder_->objectName());
  files_folder_->escaped = [this] { refresh(); };
  connect(files_folder_, &QLineEdit::editingFinished, this, [this] { edit_files_folder(files_folder_->text()); });
  folder_row->addWidget(files_folder_, 1);
  auto* browse = new QPushButton(QStringLiteral("Browse…"), this);
  browse->setObjectName(QStringLiteral("data.option.files_folder_browse"));
  bind_attribute_help(browse, browse->objectName());
  connect(browse, &QPushButton::clicked, this, [this] { browse_files_folder(); });
  folder_row->addWidget(browse);
  options->addLayout(folder_row, 4, 1, 1, 3);
  options->setColumnStretch(1, 1);
  options->setColumnStretch(3, 1);
  layout->addLayout(options);

  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("data.status"));
  status_->setWordWrap(true);
  status_->setTextFormat(Qt::PlainText);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bind_attribute_help(status_, status_->objectName());
  layout->addWidget(status_);

  table_ = new DataTableView(this);
  bind_attribute_help(table_, QStringLiteral("data.preview"));
  layout->addWidget(table_, 1);
}

void DataSourcePanel::setSource(const core::Uuid& source) {
  if (source_ != source) detected_ = {};
  source_ = source;
  refresh();
}

void DataSourcePanel::edit(const core::DataSourceEdit& change) {
  if (refreshing_) return;
  const auto result = editor_.data_sources.edit(source_, change);
  if (!result.ok && !result.message.empty()) status_->setText(data_text(result.message));
  if (changed_) changed_();
  refresh();
}

void DataSourcePanel::browse_files_folder() {
  const auto* record = editor_.session.document().data.find(source_);
  if (!record) return;
  const auto chosen = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = "Files Folder",
                                              .current_path = QString::fromStdString(core::data_files_folder(*record))});
  if (!chosen.isEmpty()) edit_files_folder(chosen);
}

void DataSourcePanel::edit_files_folder(const QString& folder) {
  const auto* record = editor_.session.document().data.find(source_);
  if (refreshing_ || !record) return;
  core::DataSourceEdit change;
  change.files_folder = std::string{};
  if (const auto text = folder.trimmed().toUtf8().toStdString(); !text.empty()) {
    change.files_folder = core::reference_utf8_path(core::reference_file_path(text));
    change.files_folder_relative = true;
  }
  if (*change.files_folder != record->files_folder) edit(change);
  refresh();
}

void DataSourcePanel::detect() {
  const auto* entry = editor_.data_sources.entry(source_);
  const auto* record = editor_.session.document().data.find(source_);
  std::string digest = entry ? std::string(entry->bytes.digest()) : std::string{};
  if (record) digest += core::data_format_name(record->format);
  if (digest == detected_.digest) return;
  detected_ = {};
  detected_.digest = digest;
  if (!record || !entry || !entry->bytes.has_bytes()) return;
  if (record->format == core::DataFormat::json) {
    const auto* json = entry->table ? entry->table->json() : nullptr;
    if (!json) {
      detected_.digest.clear();  // Not parsed yet: look again on the next refresh.
      return;
    }
    detected_.lists = core::data_json_arrays(*json);
    detected_.records = core::detect_data_json_records(*json);
    return;
  }
  const auto& bytes = entry->bytes->bytes;
  auto prefix = std::span<const std::uint8_t>(bytes.data(), std::min(bytes.size(), kDetectBytes));
  const auto encoding = core::detect_data_encoding(prefix);
  if ((encoding == core::DataEncoding::utf16le || encoding == core::DataEncoding::utf16be) && prefix.size() % 2)
    prefix = prefix.first(prefix.size() - 1);
  const auto text = core::decode_data_text(prefix, encoding);
  const auto delimiter = record->format == core::DataFormat::tsv ? core::DataDelimiter::tab : core::detect_data_delimiter(text);
  const auto records = core::split_data_records(text, core::data_delimiter_char(delimiter), core::kDataDetectRecords);
  detected_.encoding = static_cast<int>(encoding);
  detected_.delimiter = static_cast<int>(delimiter);
  detected_.decimal = static_cast<int>(core::detect_data_decimal(records, record->header));
}

void DataSourcePanel::fill_records(const core::DataSourceIntent& record) {
  auto paths = detected_.lists;
  // An object as a whole is one row; a root list is already among the lists.
  const bool root = std::ranges::any_of(paths, [](const core::DataJsonArray& list) { return list.path.empty(); });
  if (!root) paths.insert(paths.begin(), core::DataJsonArray{});
  QStringList choices;
  int current = -1;
  for (const auto& list : paths) {
    if (list.path == record.records_path) current = static_cast<int>(choices.size());
    auto choice = data_records_text(list.path);
    if (!list.path.empty() || root)
      choice += QStringLiteral("  ·  %1 %2").arg(list.items).arg(list.items == 1 ? QStringLiteral("item") : QStringLiteral("items"));
    choices.push_back(choice);
  }
  fill_choice_menu(*records_, choices, current, {}, [this, paths](int index) {
    core::DataSourceEdit change;
    change.records_path = paths[static_cast<std::size_t>(index)].path;
    edit(change);
  });
  // The button names the path alone; it also shows one the data does not hold (any more).
  records_->setText(data_records_text(record.records_path) +
                    (record.records_path == detected_.records ? QStringLiteral(" (detected)") : QString{}));
}

void DataSourcePanel::refresh() {
  const auto* record = editor_.session.document().data.find(source_);
  const auto* entry = editor_.data_sources.entry(source_);
  setEnabled(record != nullptr);
  if (!record) {
    status_->setText(QStringLiteral("This Data Source was removed."));
    table_->setTable(nullptr);
    return;
  }
  refreshing_ = true;
  detect();
  {
    const QSignalBlocker blocker(header_);
    header_->setChecked(record->header);
  }
  const bool json = record->format == core::DataFormat::json;
  for (auto* option : text_options_) option->setVisible(!json);
  records_label_->setVisible(json);
  records_->setVisible(json);
  if (json) fill_records(*record);
  // JSON keys are the titles; only rows written as plain lists can start with a header.
  header_->setVisible(!entry || !entry->table || !entry->table->keyed());
  const bool waiting = editor_.data_sources.store().waiting(source_);
  {
    const QSignalBlocker blocker(hold_);
    hold_->setChecked(editor_.data_sources.store().held(source_));
  }
  const auto suffix = [](int stored, int detected) {
    return stored == detected ? QStringLiteral(" (detected)") : QString{};
  };
  const auto id = source_;
  const auto delimiter = static_cast<int>(record->delimiter);
  fill_choice_menu(*delimiter_, kDelimiters, delimiter, suffix(delimiter, detected_.delimiter), [this](int index) {
    core::DataSourceEdit change;
    change.delimiter = static_cast<core::DataDelimiter>(index);
    edit(change);
  });
  delimiter_->setEnabled(record->format != core::DataFormat::tsv);
  const auto encoding = static_cast<int>(record->encoding);
  fill_choice_menu(*encoding_, kEncodings, encoding, suffix(encoding, detected_.encoding), [this](int index) {
    core::DataSourceEdit change;
    change.encoding = static_cast<core::DataEncoding>(index);
    edit(change);
  });
  const auto decimal = static_cast<int>(record->decimal);
  fill_choice_menu(*decimal_, kDecimals, decimal, suffix(decimal, detected_.decimal), [this](int index) {
    core::DataSourceEdit change;
    change.decimal = static_cast<core::DataDecimal>(index);
    edit(change);
  });
  fill_choice_menu(*mode_, kReloadModes, static_cast<int>(record->reload), {}, [this](int index) {
    core::DataSourceEdit change;
    change.reload = static_cast<core::DataReloadMode>(index);
    edit(change);
  });
  const bool file = !record->locator.empty();
  const bool url = !record->url.empty();
  reload_button_->setEnabled(file || url);
  poll_label_->setVisible(url);
  poll_->setVisible(url);
  {
    const QSignalBlocker blocker(poll_->editor());
    poll_->editor()->setValue(record->poll_seconds);
  }
  {
    const QSignalBlocker blocker(files_folder_);
    if (!files_folder_->hasFocus() || !files_folder_->isModified())
      files_folder_->setText(QString::fromStdString(record->files_folder));
    const auto folder = core::data_files_folder(*record);
    files_folder_->setPlaceholderText(folder.empty() ? QStringLiteral("Not set: needed for relative file names")
                                                     : QString::fromStdString(folder) + QStringLiteral(" (default)"));
  }
  const bool changed_on_disk = !waiting && file && file_changed && file_changed(id);
  reload_button_->setText(changed_on_disk ? QStringLiteral("File changed — Reload") : QStringLiteral("Reload"));
  auto line = data_source_status_line(entry);
  if (entry && (entry->status == core::DataSourceStatus::ok || entry->status == core::DataSourceStatus::warning) &&
      !entry->warnings.empty()) {
    const auto count = entry->warnings.size();
    line = (count == 1 ? QStringLiteral("Warning: ") : QStringLiteral("%1 warnings. Latest: ").arg(count)) +
        data_text(entry->warnings.back());
  }
  if (!file && !url) line = QStringLiteral("This source has no file: its data is pushed by a script and saved with the document.");
  if (waiting) line = QStringLiteral("New data waiting. Turn Hold off to show it.");
  else if (hold_->isChecked()) line = QStringLiteral("On Hold: new data waits until you turn Hold off. ") + line;
  if (const auto note = data_source_location_note(*record); !note.isEmpty()) line += QLatin1Char(' ') + note;
  status_->setText(line);
  table_->setTable(entry ? entry->table : nullptr);
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
