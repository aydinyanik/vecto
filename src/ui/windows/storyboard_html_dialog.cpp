// The Export Storyboard HTML dialog and its progress window (storyboard_html.hpp).
#include "storyboard_html.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "segmented_checkbox.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {

constexpr std::array kSizeLabels{"Up to 1280 px wide", "Half", "Full"};

void help(QWidget* widget, const char* id, const QString& label) {
  const auto name = QString::fromLatin1(id);
  widget->setObjectName(name);
  widget->setAccessibleName(label);
  widget->setToolTip(attribute_tooltip(name));
  bind_attribute_help(widget, name, {}, label);
}

// The export's progress, non-modal: the UI stays responsive while the shots render. Cancel
// stops the export; the poll keeps the export alive until its worker has stopped.
void watch_export(std::shared_ptr<StoryboardHtmlExport> job, QWidget* parent, std::function<void(QString)> failed) {
  QPointer<ProgressDialog> progress = new ProgressDialog(parent ? parent->window() : nullptr,
                                                         QStringLiteral("Export Storyboard HTML"),
                                                         QStringLiteral("Preparing the shots…"));
  progress->setAttribute(Qt::WA_DeleteOnClose);
  help(progress->bar(), "StoryboardHtmlProgress", QStringLiteral("Export progress"));
  progress->bar()->setTextVisible(true);
  progress->set_range(0, 1000);
  progress->set_value(0);
  progress->set_cancel_handler([job] { job->cancel(); });
  progress->show();
  auto* poll = new QTimer(QCoreApplication::instance());
  poll->setInterval(100);
  QObject::connect(poll, &QTimer::timeout, poll, [job, progress, poll, failed] {
    const auto state = job->state();
    if (state == StoryboardHtmlExport::State::running) {
      if (progress) {
        progress->set_value(int(std::lround(job->progress() * 1000)));
        const int shot = std::min(job->shots_done() + 1, job->shot_count());
        progress->set_label_text(QStringLiteral("Rendering shot %1 of %2…").arg(shot).arg(job->shot_count()));
      }
      return;
    }
    poll->stop();
    poll->deleteLater();
    if (progress) progress->finish();
    if (state == StoryboardHtmlExport::State::failed && failed) failed(job->message());
  });
  poll->start();
}

}  // namespace

bool storyboard_html_dialog(core::EditorServices& editor, const core::Uuid& board, QWidget* parent,
                            std::function<void(QString)> failed) {
  const auto* artboard = editor.session.document().find_artboard(board);
  if (!artboard) return false;
  auto options = storyboard_html_options();
  ProductDialog dialog(parent, QStringLiteral("Export Storyboard HTML"),
                       QStringLiteral("Render every shot and write a page that plays them in a web browser, "
                                      "into a folder you can share."));
  dialog.setObjectName(QStringLiteral("StoryboardHtmlDialog"));
  dialog.set_compact_editor();
  dialog.setMinimumWidth(520);

  auto* body = new QWidget(&dialog);
  auto* form = new QGridLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  form->setHorizontalSpacing(14);
  form->setVerticalSpacing(10);
  form->setColumnStretch(1, 1);

  form->addWidget(new QLabel(QStringLiteral("Folder"), body), 0, 0);
  auto* folder = new QLineEdit(options.folder, body);
  folder->setPlaceholderText(QStringLiteral("Choose a folder for the page"));
  help(folder, "StoryboardHtmlFolder", QStringLiteral("Folder"));
  form->addWidget(folder, 0, 1);
  auto* browse = new QPushButton(QStringLiteral("Browse…"), body);
  browse->setAutoDefault(false);
  help(browse, "StoryboardHtmlBrowse", QStringLiteral("Choose folder"));
  form->addWidget(browse, 0, 2);

  form->addWidget(new QLabel(QStringLiteral("Shots as"), body), 1, 0);
  auto* kinds = new QHBoxLayout;
  kinds->setSpacing(0);
  auto* videos = new SegmentedCheckBox(QStringLiteral("Videos"), SegmentedCheckBox::Edge::left, body);
  auto* stills = new SegmentedCheckBox(QStringLiteral("Stills"), SegmentedCheckBox::Edge::right, body);
  auto* kind_group = new QButtonGroup(body);
  kind_group->setExclusive(true);
  for (auto* segment : {videos, stills}) {
    help(segment, "StoryboardHtmlShots", segment->text());
    segment->setMinimumWidth(92);
    segment->setFixedHeight(30);
    kind_group->addButton(segment);
    kinds->addWidget(segment);
  }
  (options.shots == StoryboardHtmlShots::stills ? stills : videos)->setChecked(true);
  kinds->addStretch();
  form->addLayout(kinds, 1, 1, 1, 2);

  form->addWidget(new QLabel(QStringLiteral("Size"), body), 2, 0);
  auto* size = new QComboBox(body);
  for (std::size_t i = 0; i < kSizeLabels.size(); ++i) size->addItem(QString::fromLatin1(kSizeLabels[i]), int(i));
  size->setCurrentIndex(int(options.size));
  help(size, "StoryboardHtmlSize", QStringLiteral("Size"));
  form->addWidget(size, 2, 1, 1, 2, Qt::AlignLeft);

  auto* sound = new QCheckBox(QStringLiteral("Include sound"), body);
  sound->setChecked(options.sound);
  help(sound, "StoryboardHtmlSound", QStringLiteral("Include sound"));
  form->addWidget(sound, 3, 1, 1, 2);
  auto* open = new QCheckBox(QStringLiteral("Open in browser when done"), body);
  open->setChecked(options.open);
  help(open, "StoryboardHtmlOpen", QStringLiteral("Open in browser when done"));
  form->addWidget(open, 4, 1, 1, 2);
  dialog.add_body(body);

  auto* start = dialog.add_button(QStringLiteral("Export"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  help(start, "StoryboardHtmlStart", QStringLiteral("Export"));
  auto* cancel = dialog.add_cancel_button();
  help(cancel, "StoryboardHtmlCancel", QStringLiteral("Cancel"));
  dialog.set_default_button(start);

  const auto refresh = [&] {
    sound->setEnabled(videos->isChecked());
    start->setEnabled(!folder->text().trimmed().isEmpty());
  };
  QObject::connect(folder, &QLineEdit::textChanged, &dialog, refresh);
  QObject::connect(kind_group, &QButtonGroup::buttonToggled, &dialog, [&](QAbstractButton*, bool on) {
    if (on) refresh();
  });
  QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
    const auto chosen = run_file_browser(&dialog, {.mode = FileBrowserMode::folder,
                                                   .title = QStringLiteral("Export Storyboard HTML"),
                                                   .current_path = folder->text().trimmed()});
    if (!chosen.isEmpty()) folder->setText(QDir::toNativeSeparators(chosen));
  });
  refresh();
  if (dialog.exec() != QDialog::Accepted) return false;

  options.folder = QDir::cleanPath(QDir::fromNativeSeparators(folder->text().trimmed()));
  options.shots = stills->isChecked() ? StoryboardHtmlShots::stills : StoryboardHtmlShots::videos;
  options.size = StoryboardHtmlSize(size->currentData().toInt());
  options.sound = sound->isChecked();
  options.open = open->isChecked();
  set_storyboard_html_options(options);
  try {
    watch_export(StoryboardHtmlExport::start(editor, board, options), parent, failed);
  } catch (const std::exception& error) {
    if (failed) failed(QString::fromUtf8(error.what()));
  }
  return true;
}

}  // namespace vecto::ui::windows
