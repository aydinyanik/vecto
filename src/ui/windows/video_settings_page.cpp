#include "video_settings_page.hpp"
#include "application_settings.hpp"
#include "file_browser_dialog.hpp"
#include "vecto/application/video_runtime.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QVBoxLayout>
#include <mutex>

namespace vecto::ui::windows {
namespace {
std::filesystem::path path(const QString& text) {
  const auto utf8 = text.trimmed().toUtf8();
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
QString display(const std::filesystem::path& value) { return QString::fromUtf8(value.generic_u8string().c_str()); }
}
void initialize_video_preferences() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto settings = application_settings();
    const auto saved = path(settings.value(QStringLiteral("video/externalDirectory")).toString());
    application::set_external_video_directory(saved.empty() ? saved : std::filesystem::absolute(saved));
    application::set_builtin_video_decoder_preferred(settings.value(QStringLiteral("video/builtinDecoder"), true).toBool());
  });
}
VideoSettingsPage::VideoSettingsPage(QWidget* parent) : QWidget(parent) {
  initialize_video_preferences();
  auto* layout = new QVBoxLayout(this);
  auto* title = new QLabel(QStringLiteral("Video runtime"), this);
  title->setObjectName(QStringLiteral("SettingsHeading")); layout->addWidget(title);
  runtime_ = new QComboBox(this); runtime_->setObjectName(QStringLiteral("VideoRuntime"));
  runtime_->addItems({QStringLiteral("Bundled FFmpeg (restricted codecs)"), QStringLiteral("External FFmpeg installation")});
  const auto current = application::external_video_directory();
  runtime_->setCurrentIndex(current.empty() ? 0 : 1); layout->addWidget(runtime_);
  auto* label = new QLabel(QStringLiteral("Directory containing ffmpeg and ffprobe"), this); layout->addWidget(label);
  auto* row = new QHBoxLayout;
  directory_ = new QLineEdit(display(current), this); directory_->setObjectName(QStringLiteral("FFmpegDirectory"));
  label->setBuddy(directory_); directory_->setPlaceholderText(QStringLiteral("Select the installation's bin directory"));
  browse_ = new QPushButton(QStringLiteral("Browse…"), this); browse_->setAutoDefault(false);
  browse_->setObjectName(QStringLiteral("BrowseFFmpegDirectory"));
  row->addWidget(directory_, 1); row->addWidget(browse_); layout->addLayout(row);
  builtin_ = new QCheckBox(QStringLiteral("Use built-in decoder for supported formats"), this);
  builtin_->setObjectName(QStringLiteral("VideoBuiltinDecoder"));
  builtin_->setChecked(application::builtin_video_decoder_preferred()); layout->addWidget(builtin_);
  auto* builtin_help = new QLabel(QStringLiteral(
      "Faster. Formats the built-in decoder can read are decoded inside Vecto; the external FFmpeg is used "
      "only for the rest (for example H.264, HEVC, ProRes)."), this);
  builtin_help->setWordWrap(true); builtin_help->setObjectName(QStringLiteral("SettingsHelp"));
  // Aligns the explanation with the checkbox text rather than its indicator.
  builtin_help->setContentsMargins(style()->pixelMetric(QStyle::PM_IndicatorWidth) +
      style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing), 0, 0, 0);
  layout->addWidget(builtin_help);
  auto* help = new QLabel(QStringLiteral(
      "The bundled runtime imports AV1, VP8, VP9 and FFV1 video."), this);
  help->setWordWrap(true); help->setObjectName(QStringLiteral("SettingsHelp")); layout->addWidget(help); layout->addStretch();
  const auto update = [this] {
    directory_->setEnabled(runtime_->currentIndex() == 1); browse_->setEnabled(directory_->isEnabled());
    builtin_->setEnabled(directory_->isEnabled());
    if (changed) changed();
  };
  connect(runtime_, &QComboBox::currentIndexChanged, this, update);
  connect(directory_, &QLineEdit::textChanged, this, update);
  connect(builtin_, &QCheckBox::toggled, this, update);
  connect(browse_, &QPushButton::clicked, this, [this] {
    FileBrowserRequest request; request.mode = FileBrowserMode::folder;
    request.title = QStringLiteral("Select FFmpeg directory"); request.current_path = directory_->text();
    const auto selected = run_file_browser(this, request);
    if (!selected.isEmpty()) directory_->setText(selected);
  });
  update();
}
bool VideoSettingsPage::dirty() const {
  if ((runtime_->currentIndex() == 0) != application::external_video_directory().empty()) return true;
  if (builtin_->isChecked() != application::builtin_video_decoder_preferred()) return true;
  return (runtime_->currentIndex() == 0 ? QString{} : directory_->text().trimmed()) !=
      display(application::external_video_directory());
}
QString VideoSettingsPage::apply() {
  try {
    if (runtime_->currentIndex() == 1 && directory_->text().trimmed().isEmpty())
      return QStringLiteral("Choose the directory containing ffmpeg and ffprobe.");
    const auto selected = runtime_->currentIndex() == 0 ? std::filesystem::path{} : path(directory_->text());
    application::validate_video_directory(selected);
    auto settings = application_settings();
    settings.setValue(QStringLiteral("video/externalDirectory"), display(selected));
    settings.setValue(QStringLiteral("video/builtinDecoder"), builtin_->isChecked()); settings.sync();
    if (settings.status() != QSettings::NoError) return QStringLiteral("Could not save video settings.");
    application::set_external_video_directory(selected);
    application::set_builtin_video_decoder_preferred(builtin_->isChecked());
    if (!selected.empty()) directory_->setText(display(selected));
    return {};
  } catch (const std::exception& error) { return QString::fromUtf8(error.what()); }
}
} // namespace vecto::ui::windows
