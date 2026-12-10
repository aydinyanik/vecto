#include "storyboard_html.hpp"

#include "../../application/output_capture.hpp"
#include "../../renderer/output_runner.hpp"
#include "../../renderer/skia_output.hpp"
#include "vecto/application/output.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/application/video_encoders.hpp"
#include "vecto/application/video_runtime.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/composition_time.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QDate>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QMetaObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSettings>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr std::array kShotsTokens{"videos", "stills"};
constexpr std::array kSizeTokens{"1280", "half", "full"};
constexpr std::uint32_t kPreviewWidth = 1280;
constexpr std::uint32_t kPosterQuality = 90;
const auto kTemplate = QStringLiteral(":/vecto/storyboard/storyboard-export.html");
const auto kMarker = QStringLiteral("/*VECTO_STORYBOARD_DATA*/");

const core::ArtboardCompositionIntent* shot_timing(const core::Document& document, const core::Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->composition ? &*group->composition : nullptr;
}

// The source frames a shot shows over its interval, one per source frame of board time, mapped
// as the board plays it (holds, loops and speed included).
struct ShotFrames final {
  std::optional<std::int32_t> first, last;
  bool exact{true};  // consecutive source frames, each once: the video matches the board exactly
  std::int64_t poster{};
};

ShotFrames shot_frames(const core::Document& document, const core::Uuid& id,
                       const core::ArtboardCompositionIntent& timing, const core::ArtboardIntent& source) {
  const auto& clock = source.timeline;
  const auto map = [&](double board_seconds) {
    const double elapsed = core::composition_elapsed_seconds(document, id, timing.in_seconds, board_seconds,
                                                             timing.speed);
    return core::composition_source_seconds(timing, board_seconds, clock.playback_start, clock.playback_end,
                                            clock.fps, elapsed);
  };
  const auto frame_of = [&](double seconds) {
    return static_cast<std::int64_t>(std::floor(seconds * clock.fps + 1e-9));
  };
  ShotFrames result;
  const double length = std::clamp(timing.out_seconds - timing.in_seconds, 0.0, 1e6);
  const auto count = std::clamp<std::int64_t>(std::llround(length * clock.fps), 1, 1000000);
  std::optional<std::int64_t> previous;
  for (std::int64_t k = 0; k < count; ++k) {
    const auto seconds = map(timing.in_seconds + double(k) / clock.fps);
    if (!seconds) {
      result.exact = false;
      continue;
    }
    const auto frame = std::clamp<std::int64_t>(frame_of(*seconds), -1000000000, 1000000000);
    if (previous && frame != *previous + 1) result.exact = false;
    previous = frame;
    result.first = std::int32_t(std::min<std::int64_t>(frame, result.first.value_or(std::int32_t(frame))));
    result.last = std::int32_t(std::max<std::int64_t>(frame, result.last.value_or(std::int32_t(frame))));
  }
  // The poster: the frame halfway through the shot, as the Storyboard card shows it.
  const double last_start = std::max(timing.in_seconds, timing.out_seconds - 1.0 / clock.fps);
  const double middle = timing.in_seconds + 0.5 * (last_start - timing.in_seconds);
  result.poster = frame_of(map(middle).value_or(clock.playback_start / clock.fps));
  return result;
}

// Output pixels for `source` at the chosen size: an even width and height (4:2:0 video).
core::RasterExportPreset sized_preset(const core::Document& document, const core::ArtboardIntent& source,
                                      StoryboardHtmlSize size) {
  core::RasterExportPreset preset;
  preset.format = core::OutputFormat::png;
  const auto full = application::resolve_output_size(document, source, preset).width;
  std::uint32_t width = full;
  if (size == StoryboardHtmlSize::half) width = full / 2;
  if (size == StoryboardHtmlSize::up_to_1280) width = std::min(full, kPreviewWidth);
  width = std::max<std::uint32_t>(2, width & ~1U);
  preset.sizing = core::OutputSizing::exact_width;
  for (int attempt = 0; attempt < 64 && width >= 2; ++attempt, width -= 2) {
    preset.exact_pixels = width;
    const auto resolved = application::resolve_output_size(document, source, preset);
    if (resolved.width % 2 == 0 && resolved.height % 2 == 0) return preset;
  }
  preset.exact_pixels = std::max<std::uint32_t>(2, (std::min(full, kPreviewWidth)) & ~1U);
  return preset;
}

// The browser-playable encoder: H.264 when the FFmpeg installation has a software or system
// encoder for it, otherwise AV1 (the bundled FFmpeg's libaom). Both in MP4 with 4:2:0.
struct VideoEncoding final {
  core::OutputFormat format{core::OutputFormat::av1};
  std::string encoder;  // FFmpeg H.264 encoder name
};

VideoEncoding browser_encoding(std::stop_token stop) {
  try {
    const auto catalog = application::discover_video_encoders(application::video_executable("ffmpeg"), stop);
    for (const auto* name : {"libx264", "libopenh264", "h264_videotoolbox", "h264_mf"}) {
      const auto found = std::ranges::find(catalog.encoders, std::string_view(name), &application::VideoEncoder::name);
      if (found == catalog.encoders.end() || found->codec != "h264") continue;
      const auto containers = application::video_encoder_containers(catalog, "h264");
      if (std::ranges::find(containers, "mp4") != containers.end()) return {core::OutputFormat::ffmpeg, name};
    }
  } catch (const std::exception&) {
    if (stop.stop_requested()) throw;
    // No catalog: the AV1 encode reports what is missing.
  }
  return {};
}

void apply_video(core::RasterExportPreset& preset, const VideoEncoding& encoding, const application::OutputSize& size,
                 double fps) {
  preset.format = encoding.format;
  if (encoding.format == core::OutputFormat::ffmpeg) {
    // About 0.15 bits per pixel: clean review quality at small file sizes.
    const double kbps = double(size.width) * size.height * fps * 0.15 / 1000;
    preset.ffmpeg.encoder = encoding.encoder;
    preset.ffmpeg.codec = "h264";
    preset.ffmpeg.container = "mp4";
    preset.ffmpeg.bitrate_kbps = std::uint32_t(std::clamp(kbps, 1000.0, 50000.0));
    return;
  }
  preset.av1.container = core::Av1Container::mp4;
  preset.av1.rate_control = core::Av1RateControl::constant_quality;
  preset.av1.quality = 34;
  preset.av1.speed = 8;
  preset.av1.bit_depth = 8;
  preset.av1.chroma = core::Av1Chroma::yuv420;
}

QString path_text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
std::filesystem::path file_path(const QString& path) { return std::filesystem::path(path.toStdU16String()); }

void remove_existing(const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::remove(path, error);
  if (error && std::filesystem::exists(path))
    throw std::runtime_error("Cannot replace " + path.filename().string() + ": " + error.message());
}

QString padded(int number, int digits) { return QStringLiteral("%1").arg(number, digits, 10, QLatin1Char('0')); }

}  // namespace

StoryboardHtmlOptions storyboard_html_options() {
  QSettings settings;
  StoryboardHtmlOptions options;
  options.folder = settings.value(QStringLiteral("storyboard/html/folder")).toString();
  options.shots = storyboard_html_shots(settings.value(QStringLiteral("storyboard/html/shots")).toString())
                      .value_or(StoryboardHtmlShots::videos);
  options.size = storyboard_html_size(settings.value(QStringLiteral("storyboard/html/size")).toString())
                     .value_or(StoryboardHtmlSize::up_to_1280);
  options.sound = settings.value(QStringLiteral("storyboard/html/sound"), true).toBool();
  options.open = settings.value(QStringLiteral("storyboard/html/open"), true).toBool();
  return options;
}

void set_storyboard_html_options(const StoryboardHtmlOptions& options) {
  QSettings settings;
  settings.setValue(QStringLiteral("storyboard/html/folder"), options.folder);
  settings.setValue(QStringLiteral("storyboard/html/shots"), QString::fromLatin1(kShotsTokens[std::size_t(options.shots)]));
  settings.setValue(QStringLiteral("storyboard/html/size"), QString::fromLatin1(kSizeTokens[std::size_t(options.size)]));
  settings.setValue(QStringLiteral("storyboard/html/sound"), options.sound);
  settings.setValue(QStringLiteral("storyboard/html/open"), options.open);
}

std::optional<StoryboardHtmlShots> storyboard_html_shots(QStringView token) {
  for (std::size_t i = 0; i < kShotsTokens.size(); ++i)
    if (token.compare(QLatin1StringView(kShotsTokens[i])) == 0) return StoryboardHtmlShots(int(i));
  return std::nullopt;
}

std::optional<StoryboardHtmlSize> storyboard_html_size(QStringView token) {
  for (std::size_t i = 0; i < kSizeTokens.size(); ++i)
    if (token.compare(QLatin1StringView(kSizeTokens[i])) == 0) return StoryboardHtmlSize(int(i));
  return std::nullopt;
}

struct StoryboardHtmlExport::Impl final {
  struct Shot final {
    QString name;
    std::shared_ptr<const application::OutputSnapshot> capture;
    bool video{};
    application::OutputFrameRange range;
    std::int64_t poster_frame{};
    bool flatten{};  // transparent artboard: the JPEG poster is flattened onto the video's matte
    std::filesystem::path poster, movie;
    // The shot's voice-over (storyboard_voice.hpp), copied beside the page; empty without one.
    std::filesystem::path voice_source, voice;
  };

  StoryboardHtmlOptions options;
  std::filesystem::path directory;
  QJsonObject data;  // the page's data, complete before the worker starts
  std::vector<Shot> shots;
  QStringList approximate;
  std::atomic<int> state{int(State::running)};
  std::atomic<int> done{};
  std::atomic<double> fraction{};
  mutable std::mutex mutex;
  QString message;
  QStringList files;
  std::jthread worker;  // last: joins before the members it uses go away

  void written(const std::filesystem::path& path) {
    const std::scoped_lock lock(mutex);
    files.append(path_text(path));
  }

  void render_shot(Shot& shot, std::size_t index, renderer::OutputRenderer& output,
                   std::optional<VideoEncoding>& encoding, std::stop_token stop) {
    application::OutputBatch batch;
    batch.tracked = false;  // no vecto-job-*.json audit report beside the page
    auto poster = *shot.capture;
    poster.frame = shot.poster_frame;
    poster.preset.format = core::OutputFormat::jpeg;
    poster.preset.jpeg_quality = kPosterQuality;
    if (const auto* artboard = poster.document.find_artboard(poster.artboard); artboard && shot.flatten) {
      // A transparent artboard's poster sits on the matte its video is flattened onto.
      const auto matte = application::video_matte(core::artboard_background(*artboard), poster.transparency_background);
      (void)poster.document.set_artboard_background(poster.artboard, matte, false);
    }
    batch.files.push_back({std::move(poster), shot.poster, false});
    if (!shot.voice.empty()) {
      std::error_code error;
      std::filesystem::create_directories(shot.voice.parent_path(), error);
      if (!error) std::filesystem::copy_file(shot.voice_source, shot.voice, std::filesystem::copy_options::overwrite_existing, error);
      if (error) throw std::runtime_error(shot.name.toStdString() + ": cannot copy its voice-over: " + error.message());
      written(shot.voice);
    }
    if (shot.video) {
      if (!encoding) encoding = browser_encoding(stop);
      auto source = *shot.capture;
      const auto* board = source.document.find_artboard(source.artboard);
      apply_video(source.preset, *encoding, source.size, board ? board->timeline.fps : 30.0);
      auto movie = application::make_output_sequence(std::move(source), shot.range,
                                                     shot.movie.parent_path() / shot.movie.stem());
      auto& file = movie.files.front();
      file.destination = shot.movie;
      file.audio = options.sound;
      batch.files.push_back(std::move(file));
    }
    for (auto& file : batch.files) {
      file.collision = application::OutputCollision::stop;
      remove_existing(file.destination);
    }
    renderer::OutputRunCallbacks callbacks;
    const double files = double(batch.files.size());
    callbacks.progress = [this, index, files](const renderer::OutputRunProgress& progress) noexcept {
      const double rows = progress.rows_total ? double(progress.rows_complete) / double(progress.rows_total) : 0.0;
      const double within = std::clamp((progress.completed + rows) / files, 0.0, 1.0);
      fraction = (double(index) + within) / double(shots.size());
    };
    const auto result = renderer::run_output_batch(batch, output, stop, {.preview_only = false, .collect_preview = false},
                                                   callbacks);
    for (const auto& file : batch.files)
      if (file.published) written(file.output_path());
    if (result.state == renderer::OutputRunState::cancelled || stop.stop_requested())
      throw std::runtime_error("Export cancelled");
    if (result.state != renderer::OutputRunState::completed)
      throw std::runtime_error(shot.name.toStdString() + ": " + result.diagnostic);
  }

  // index.html last, atomically: the page exists only when every file it names does.
  void write_page() {
    QFile source(kTemplate);
    if (!source.open(QIODevice::ReadOnly)) throw std::runtime_error("The storyboard page template is missing from this build");
    auto html = QString::fromUtf8(source.readAll());
    if (html.count(kMarker) != 1) throw std::runtime_error("The storyboard page template has no data marker");
    auto json = QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
    json.replace(QStringLiteral("</"), QStringLiteral("<\\/"));  // never closes the data script
    html.replace(kMarker, json);
    const auto index = directory / "index.html";
    QSaveFile page(path_text(index));
    const auto bytes = html.toUtf8();
    if (!page.open(QIODevice::WriteOnly) || page.write(bytes) != bytes.size() || !page.commit())
      throw std::runtime_error("Cannot write index.html: " + page.errorString().toStdString());
    written(index);
  }

  void run(std::stop_token stop) {
    try {
      renderer::OutputRenderer output;
      std::optional<VideoEncoding> encoding;
      for (std::size_t i = 0; i < shots.size(); ++i) {
        if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
        render_shot(shots[i], i, output, encoding, stop);
        shots[i].capture.reset();  // release the capture as soon as its shot is written
        ++done;
        fraction = double(i + 1) / double(shots.size());
      }
      write_page();
      state = int(State::completed);
      if (options.open) {
        const auto url = QUrl::fromLocalFile(path_text(directory / "index.html"));
        QMetaObject::invokeMethod(QCoreApplication::instance(), [url] { QDesktopServices::openUrl(url); },
                                  Qt::QueuedConnection);
      }
    } catch (const std::exception& error) {
      const std::scoped_lock lock(mutex);
      if (stop.stop_requested()) {
        state = int(State::cancelled);
      } else {
        message = QString::fromUtf8(error.what());
        state = int(State::failed);
      }
    }
  }
};

std::shared_ptr<StoryboardHtmlExport> StoryboardHtmlExport::start(core::EditorServices& editor, const core::Uuid& board_id,
                                                                  const StoryboardHtmlOptions& options) {
  const auto& document = editor.session.document();
  const auto* board = document.find_artboard(board_id);
  if (!board) throw std::runtime_error("The board does not exist");
  if (options.folder.isEmpty() || !QDir::isAbsolutePath(options.folder))
    throw std::runtime_error("Choose a folder for the storyboard page");
  struct Source final {
    core::Uuid id;
    const core::ArtboardCompositionIntent* timing;
    const core::ArtboardIntent* artboard;
  };
  std::vector<Source> sources;
  for (const auto& id : editor.artboards.storyboard_shots(board_id)) {
    const auto* timing = shot_timing(document, id);
    const auto* artboard = timing ? document.find_artboard(timing->source) : nullptr;
    if (artboard) sources.push_back({id, timing, artboard});
  }
  if (sources.empty()) throw std::runtime_error("The board has no shots to export");

  const bool videos = options.shots == StoryboardHtmlShots::videos;
  const QDir folder(options.folder);
  QStringList subfolders{QStringLiteral("posters")};
  if (videos) subfolders.append(QStringLiteral("shots"));
  for (const auto& sub : subfolders) {
    if (!folder.mkpath(sub)) throw std::runtime_error("Cannot create the folder " + folder.filePath(sub).toStdString());
  }

  auto impl = std::make_unique<Impl>();
  impl->options = options;
  impl->directory = file_path(folder.absolutePath());
  const int digits = std::max(2, int(QString::number(sources.size()).size()));
  std::map<std::string, std::shared_ptr<const application::OutputSnapshot>> captures;
  QJsonArray shots;
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const auto& [id, timing, artboard] = sources[i];
    const int number = int(i) + 1;
    const auto frames = shot_frames(document, id, *timing, *artboard);
    Impl::Shot shot;
    shot.name = QString::fromUtf8(std::string(document.name_of(id)));
    shot.video = videos && frames.first && *frames.last > *frames.first;
    if (shot.video) shot.range = {*frames.first, *frames.last, 1};
    shot.poster_frame = frames.poster;
    const auto preset = sized_preset(document, *artboard, options.size);
    const auto key = artboard->id.text() + '|' + std::to_string(preset.exact_pixels);
    auto& capture = captures[key];
    if (!capture)
      capture = std::make_shared<const application::OutputSnapshot>(
          application::capture_replay_output(editor, artboard->id, preset));
    shot.capture = capture;
    auto jpeg = preset;
    jpeg.format = core::OutputFormat::jpeg;
    try {
      application::validate_output_preset(jpeg, core::artboard_background(*artboard));
    } catch (const std::exception&) {
      shot.flatten = true;
    }
    const auto stem = padded(number, digits);
    const auto poster = QStringLiteral("posters/") + stem + QStringLiteral(".jpg");
    const auto movie = QStringLiteral("shots/") + stem + QStringLiteral(".mp4");
    shot.poster = impl->directory / file_path(poster);
    shot.movie = impl->directory / file_path(movie);
    if (shot.video && !frames.exact) impl->approximate.append(shot.name);
    // Voice-over: the shot's generated clip, played by the page in step with the shot.
    QJsonObject voice;
    const auto* clip = timing->voice_clip.text().empty() ? nullptr : document.raster.find_image(timing->voice_clip);
    if (options.sound && clip && core::is_editorial_audio(*clip) && !clip->video->editorial->muted) {
      const auto file = QStringLiteral("voices/") + stem + QStringLiteral(".wav");
      shot.voice_source = std::filesystem::path(std::u8string(clip->locator.begin(), clip->locator.end()));
      shot.voice = impl->directory / file_path(file);
      voice = QJsonObject{{"src", file},
                          {"at", clip->video->start_seconds - timing->in_seconds},
                          {"from", clip->video->source_in},
                          // An unset out point plays the file to its end.
                          {"to", clip->video->source_out > clip->video->source_in ? clip->video->source_out
                                                                                  : clip->video->duration_seconds}};
    }

    QString next;
    if (const auto* transition = core::shot_choice(timing->details, core::ShotDetail::transition))
      next = QString::fromUtf8(transition->label.data(), qsizetype(transition->label.size()));
    shots.append(QJsonObject{
        {"number", number},
        {"name", shot.name},
        {"kind", shot.video ? "video" : "still"},
        {"src", shot.video ? movie : poster},
        {"poster", poster},
        {"in", timing->in_seconds},
        {"length", std::max(0.0, timing->out_seconds - timing->in_seconds)},
        {"camera", QString::fromStdString(core::shot_camera_line(timing->details))},
        {"action", QString::fromStdString(timing->action)},
        {"dialogue", QString::fromStdString(timing->dialogue)},
        {"voice", voice.isEmpty() ? QJsonValue() : QJsonValue(voice)},
        {"next", next}});
    impl->shots.push_back(std::move(shot));
  }
  impl->data = QJsonObject{
      {"board", QString::fromStdString(board->name)},
      // The page is in English, so its date is too ("16 Nov 2026"), whatever the system language.
      {"exported", QLocale(QLocale::English).toString(QDate::currentDate(), QStringLiteral("d MMM yyyy"))},
      {"fps", board->timeline.fps},
      {"width", int(std::lround(board->width))},
      {"height", int(std::lround(board->height))},
      {"shots", shots}};

  auto* worker = impl.get();
  auto result = std::shared_ptr<StoryboardHtmlExport>(new StoryboardHtmlExport(std::move(impl)));
  worker->worker = std::jthread([worker](std::stop_token stop) { worker->run(stop); });
  return result;
}

StoryboardHtmlExport::StoryboardHtmlExport(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
StoryboardHtmlExport::~StoryboardHtmlExport() = default;

void StoryboardHtmlExport::cancel() { impl_->worker.request_stop(); }

StoryboardHtmlExport::State StoryboardHtmlExport::state() const { return State(impl_->state.load()); }

QString StoryboardHtmlExport::message() const {
  const std::scoped_lock lock(impl_->mutex);
  return impl_->message;
}

int StoryboardHtmlExport::shot_count() const { return int(impl_->shots.size()); }
int StoryboardHtmlExport::shots_done() const { return impl_->done.load(); }
double StoryboardHtmlExport::progress() const { return impl_->fraction.load(); }
QString StoryboardHtmlExport::index_path() const { return path_text(impl_->directory / "index.html"); }

QStringList StoryboardHtmlExport::files() const {
  const std::scoped_lock lock(impl_->mutex);
  return impl_->files;
}

QStringList StoryboardHtmlExport::approximate_shots() const { return impl_->approximate; }
const StoryboardHtmlOptions& StoryboardHtmlExport::options() const { return impl_->options; }

}  // namespace vecto::ui::windows
