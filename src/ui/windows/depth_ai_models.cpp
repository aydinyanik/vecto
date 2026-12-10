#include "depth_ai_models.hpp"
#include "../../application/depth_ai_estimator.hpp"
#include "asset_pack_archive.hpp"
#include "asset_tag_model.hpp"
#include "https_download.hpp"
#include "vecto/core/depth_ai_field.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUrl>
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

// Resources of a static library must be registered from the global namespace.
static void initialize_depth_ai_resources() { Q_INIT_RESOURCE(vecto_asset_tags); }

namespace vecto::ui::windows {
namespace {
constexpr auto kFamily = "video-depth-anything-split";
// Multi-view depth and dense matching for camera tracking, not Depth (AI) Field models.
constexpr auto kMultiViewFamily = "vggt";
constexpr auto kDenseMatcherFamily = "roma";
constexpr auto kFeatureMatcherFamily = "aliked-lightglue";
// Kokoro text-to-speech with misaki's pronunciation dictionaries: storyboard voice-over.
constexpr auto kVoiceFamily = "kokoro";
constexpr std::array<const char*, 4> kVoiceDictionaries{"us_gold.json", "us_silver.json", "gb_gold.json", "gb_silver.json"};
constexpr std::uint64_t kMaximumFileBytes = std::uint64_t(4) << 30;
constexpr std::uint64_t kMaximumListBytes = 1 << 20;

struct RuntimeRelease final {
  QString archive;
  QString archive_sha256;
  std::uint64_t archive_bytes{};
  QString plugin_url;
  QString plugin_sha256;
  std::uint64_t plugin_bytes{};
  // From application::depth_ai_runtime_layout(), which the CLI's model scan shares.
  QString library;
  QString plugin_library;
};

QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

// The runtime comes from Microsoft's GitHub releases, and the GPU plugin from Microsoft's
// PyPI package, the only place it is published. Both are pinned by SHA-256.
std::optional<RuntimeRelease> runtime_release() {
  const auto layout = application::depth_ai_runtime_layout();
  if (!layout) return std::nullopt;
  std::optional<RuntimeRelease> release;
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  release = RuntimeRelease{
      "onnxruntime-win-x64-1.31.1.zip", "5869e26bb25314375f2d5ef1877e3ea06b1543d6c710e6e4a1ec2f7177ab4b2c", 82929944,
      "https://files.pythonhosted.org/packages/7e/36/9935a5b7851099da3da81d9e04f3021bcc61a5a1039e6c098cf08e5c6607/"
      "onnxruntime_ep_webgpu-0.5.0-py3-none-win_amd64.whl",
      "713b94e7b4ce5979a356e19b926ecba2c0d4ba24f857ef4bbb11c75c37cc5b61", 13608886};
#elif defined(__APPLE__) && defined(__aarch64__)
  release = RuntimeRelease{
      "onnxruntime-osx-arm64-1.31.1.tgz", "2e1344a1926ee50eb25b38153cb6992c3567515aef0e677a1a520a1798896d6f", 36936435,
      "https://files.pythonhosted.org/packages/2c/c3/e047d38981e7d6f198f92b488e2c9cd12e45c73017ec851996ea69778922/"
      "onnxruntime_ep_webgpu-0.5.0-py3-none-macosx_14_0_universal2.whl",
      "c9a757c7afaf114fde86993420810ff616e2d3046d42ae419bb0c8b9ebcf57fb", 4864395};
#elif defined(__linux__) && defined(__x86_64__)
  release = RuntimeRelease{
      "onnxruntime-linux-x64-1.31.1.tgz", "c849e36a1ef3e22d4ff217b9d1ce4a3cf5b9467b975610913ae959ad5b16bdc9", 11413655,
      "https://files.pythonhosted.org/packages/e2/1d/ac0ccbe8bd6435b6e1946fea964790ffa3d73ee2513775e90958fd6b860e/"
      "onnxruntime_ep_webgpu-0.5.0-py3-none-manylinux_2_28_x86_64.whl",
      "b6baa3e223d9a679023388b1179e5597b6bc0d282ba72f2afe38d46ef37deeb4", 6935993};
#endif
  if (!release) return std::nullopt;
  release->library = text(layout->library);
  release->plugin_library = text(layout->plugin);
  return release;
}

void require(bool ok, const QString& message) {
  if (!ok) throw std::runtime_error(message.toStdString());
}

QString storage() { return default_tag_storage(); }
QString runtime_directory() {
  const auto layout = application::depth_ai_runtime_layout();
  return storage() + "/" + (layout ? text(layout->folder) : QString());
}
QString model_directory(const QString& id) { return storage() + "/depth-models/" + id; }

bool host_is_github_or_hugging_face(const QString& host) {
  return host == "huggingface.co" || host.endsWith(".huggingface.co") || host.endsWith(".hf.co") || host == "github.com" ||
      host.endsWith(".githubusercontent.com");
}

bool secure_url(const QUrl& url) {
  return url.isValid() && url.scheme() == "https" && url.userInfo().isEmpty() && (url.port(-1) == -1 || url.port() == 443);
}

bool model_url_allowed(const QString& value) {
  const QUrl url(value, QUrl::StrictMode);
  return secure_url(url) && host_is_github_or_hugging_face(url.host().toLower());
}

bool runtime_url_allowed(const QString& value) {
  const QUrl url(value, QUrl::StrictMode);
  return secure_url(url) && (host_is_github_or_hugging_face(url.host().toLower()) || url.host().toLower() == "files.pythonhosted.org");
}

// A model file streamed to `path` (never held in memory: VGGT's weights are 2.4 GB), hashed on the
// way; the file is committed only when its size and SHA-256 match.
void download_to(const QString& path, const QString& url, std::uint64_t bytes, const QString& sha256,
                 bool (*allowed)(const QString&), const std::atomic_bool& cancelled, std::stop_token stop,
                 const PackTransferProgress& progress, const QString& phase) {
  require(!stop.stop_requested(), "Download cancelled");
  QSaveFile file(path);
  require(file.open(QIODevice::WriteOnly), "Cannot save the download");
  QCryptographicHash hash(QCryptographicHash::Sha256);
  std::uint64_t written{};
  HttpsRequest request{url, "application/octet-stream", "Vecto Optional AI/1.0", allowed};
  request.sink = [&](const char* data, std::size_t size) {
    hash.addData(QByteArrayView(data, static_cast<qsizetype>(size)));
    written += size;
    return file.write(data, static_cast<qint64>(size)) == static_cast<qint64>(size);
  };
  const auto response = bounded_https_get(request, bytes, cancelled, [&](auto complete, auto total) {
    if (progress) progress(phase, complete, total);
  });
  if (!response.ok()) throw std::runtime_error(response.error.toStdString());
  require(!stop.stop_requested(), "Download cancelled");
  require(written == bytes && hash.result().toHex() == sha256.toLatin1(),
          "The download failed its size or SHA-256 check, so it was discarded. Check the entry in the model list, or retry.");
  require(file.commit(), "Cannot save the download");
}

QByteArray download(const QString& url, std::uint64_t bytes, const QString& sha256, bool (*allowed)(const QString&),
                    const std::atomic_bool& cancelled, std::stop_token stop, const PackTransferProgress& progress, const QString& phase) {
  require(!stop.stop_requested(), "Download cancelled");
  auto response = bounded_https_get({url, "application/octet-stream", "Vecto Optional AI/1.0", allowed}, bytes, cancelled,
                                    [&](auto complete, auto total) {
                                      if (progress) progress(phase, complete, total);
                                    });
  if (!response.ok()) throw std::runtime_error(response.error.toStdString());
  require(!stop.stop_requested(), "Download cancelled");
  const auto hash = QCryptographicHash::hash(response.bytes, QCryptographicHash::Sha256).toHex();
  require(std::uint64_t(response.bytes.size()) == bytes && hash == sha256.toLatin1(),
          "The download failed its size or SHA-256 check, so it was discarded. Check the entry in the model list, or retry.");
  return response.bytes;
}

void save(const QString& path, const QByteArray& bytes) {
  QSaveFile file(path);
  require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(), "Cannot save the download");
}

void publish(const QString& stage, const QString& destination) {
  QDir().mkpath(QFileInfo(destination).absolutePath());
  require(QDir().rename(stage, destination), "Cannot publish the download");
}

void install_runtime(const std::atomic_bool& cancelled, std::stop_token stop, const PackTransferProgress& progress) {
  if (depth_ai_runtime_is_installed()) return;
  const auto release = runtime_release();
  require(release.has_value(), "Depth (AI) is not available for this platform");
  QDir().mkpath(storage());
  QTemporaryDir stage(storage() + "/.depth-runtime-XXXXXX");
  require(stage.isValid(), "Cannot prepare the AI folder");
  stage.setAutoRemove(true);
  const auto write_selected = [&](const QByteArray& archive, bool zip, const std::function<bool(const QString&)>& select) {
    visit_runtime_archive(archive, zip, stop, select, [&](const QString& name, const QByteArray& data) {
      save(stage.filePath(name.section('/', -1)), data);
    });
  };

  const auto runtime = download("https://github.com/microsoft/onnxruntime/releases/download/v1.31.1/" + release->archive,
                                release->archive_bytes, release->archive_sha256, runtime_url_allowed, cancelled, stop, progress,
                                QStringLiteral("Downloading ONNX Runtime"));
  write_selected(runtime, release->archive.endsWith(".zip"), [&](const QString& name) {
    const auto base = name.section('/', -1);
    return base == release->library || base == "LICENSE" || base == "ThirdPartyNotices.txt" ||
        base.contains("onnxruntime_providers_shared");
  });
  require(QFileInfo::exists(stage.filePath(release->library)), "The runtime archive is missing its library");

  const auto plugin = download(release->plugin_url, release->plugin_bytes, release->plugin_sha256, runtime_url_allowed, cancelled,
                               stop, progress, QStringLiteral("Downloading the GPU plugin"));
  write_selected(plugin, true, [](const QString& name) {
    const auto base = name.section('/', -1).toLower();
    return name.startsWith("onnxruntime_ep_webgpu/") && (base.endsWith(".so") || base.endsWith(".dll") || base.endsWith(".dylib"));
  });
  require(QFileInfo::exists(stage.filePath(release->plugin_library)), "The GPU plugin package is missing its library");

  const auto executable = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup | QFile::ExeGroup;
  QFile::setPermissions(stage.filePath(release->library), executable);
  QFile::setPermissions(stage.filePath(release->plugin_library), executable);
  stage.setAutoRemove(false);
  publish(stage.path(), runtime_directory());
}

// A multi-view model's files keep their published names: the model refers to its data file by name.
QString url_file_name(const QString& url) {
  return QUrl(url, QUrl::StrictMode).path().section('/', -1);
}

bool safe_file_name(const QString& name, const QString& suffix) {
  if (name.size() <= suffix.size() || !name.endsWith(suffix) || name.startsWith('.')) return false;
  return std::ranges::all_of(name, [](QChar character) {
    const auto c = character.unicode();
    return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u'.' || c == u'_' ||
        c == u'-';
  });
}

// VGGT and RoMa: one .onnx and its external data file (optional for VGGT), which the model names.
// ALIKED + LightGlue: one extractor and one matcher .onnx, each without a data file.
void validate_camera_tracking_files(const DepthAiModel& model) {
  if (model.family == kFeatureMatcherFamily) {
    int extractors{}, matchers{};
    for (const auto& file : model.files) {
      require(safe_file_name(url_file_name(file.url), ".onnx"), "its links must end in a plain .onnx file name");
      if (file.role == "extractor") ++extractors;
      else if (file.role == "matcher") ++matchers;
      else require(false, "its files must have the role extractor or matcher");
    }
    require(extractors == 1 && matchers == 1, "it needs one extractor file and one matcher file");
    return;
  }
  const bool dense_matcher = model.family == kDenseMatcherFamily;
  int models{}, data{};
  for (const auto& file : model.files) {
    const auto name = url_file_name(file.url);
    if (file.role == "model") {
      ++models;
      require(safe_file_name(name, ".onnx"), "its model link must end in a plain .onnx file name");
    } else if (file.role == "data") {
      ++data;
      const bool named = safe_file_name(name, ".onnx_data") || (dense_matcher && safe_file_name(name, ".onnx.data"));
      require(named, dense_matcher ? "its data link must end in a plain .onnx.data or .onnx_data file name"
                                   : "its data link must end in a plain .onnx_data file name");
    } else {
      require(false, "its files must have the role model or data");
    }
  }
  if (dense_matcher) {
    require(models == 1 && data == 1, "it needs one model file and one data file");
  } else {
    require(models == 1 && data <= 1, "it needs one model file and at most one data file");
  }
}

// Kokoro: one model .onnx, at least one voice .bin and the four misaki dictionaries, all by published name.
void validate_voice_files(const DepthAiModel& model) {
  int models{}, voices{};
  QStringList dictionaries;
  for (const auto& file : model.files) {
    const auto name = url_file_name(file.url);
    if (file.role == "model") {
      ++models;
      require(safe_file_name(name, ".onnx"), "its model link must end in a plain .onnx file name");
    } else if (file.role == "voice") {
      ++voices;
      require(safe_file_name(name, ".bin"), "its voice links must end in a plain .bin file name");
    } else if (file.role == "dictionary") {
      require(std::ranges::any_of(kVoiceDictionaries, [&](const char* known) { return name == QLatin1String(known); }),
              "its dictionaries must be us_gold.json, us_silver.json, gb_gold.json and gb_silver.json");
      require(!dictionaries.contains(name), "it lists a dictionary twice");
      dictionaries.push_back(name);
    } else {
      require(false, "its files must have the role model, voice or dictionary");
    }
  }
  require(models == 1 && voices > 0 && dictionaries.size() == qsizetype(kVoiceDictionaries.size()),
          "it needs one model file, at least one voice and the four dictionaries");
}

void validate_entry(const DepthAiModel& model) {
  require(core::valid_depth_ai_model_id(model.id.toStdString()), "its id must use only lowercase letters, digits and hyphens");
  require(!model.name.isEmpty(), "it has no name");
  require(model.family == kFamily || model.family == kMultiViewFamily || model.family == kDenseMatcherFamily ||
              model.family == kFeatureMatcherFamily || model.family == kVoiceFamily,
          QStringLiteral("this version of Vecto cannot run the model family \"%1\"").arg(model.family));
  require(!model.license.isEmpty(), "it has no license");
  bool encoder{}, head{};
  for (const auto& file : model.files) {
    encoder = encoder || file.role == "encoder";
    head = head || file.role == "head";
    require(model_url_allowed(file.url), "each file must be an https link on Hugging Face or GitHub");
    require(file.sha256.size() == 64, "each file needs its SHA-256");
    require(file.bytes > 0 && file.bytes <= kMaximumFileBytes, "each file needs its size in bytes, at most 4 GiB");
  }
  if (depth_ai_model_is_camera_tracking(model)) {
    validate_camera_tracking_files(model);
    return;
  }
  if (depth_ai_model_is_voice(model)) {
    validate_voice_files(model);
    return;
  }
  require(encoder && head && model.files.size() == 2, "it needs one encoder file and one head file");
}

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
// Multi-view depth runs with DirectML on Windows: the WebGPU provider computes VGGT wrongly.
// The dense matcher shares this runtime: DirectML runs RoMa exactly and fastest.
// Microsoft publishes this build of ONNX Runtime only as a PyPI package; pinned by SHA-256.
constexpr std::uint64_t kDirectMlWheelBytes = 25111930;

QString multi_view_runtime_directory() {
  return storage() + "/" + text(application::kMultiViewDmlRuntimeFolder);
}

bool multi_view_runtime_installed() {
  return QFileInfo::exists(multi_view_runtime_directory() + "/" + text(application::kMultiViewDmlRuntimeLibrary)) &&
      QFileInfo::exists(multi_view_runtime_directory() + "/DirectML.dll");
}

void install_multi_view_runtime(const std::atomic_bool& cancelled, std::stop_token stop, const PackTransferProgress& progress) {
  if (multi_view_runtime_installed()) return;
  QDir().mkpath(storage());
  QTemporaryDir stage(storage() + "/.vggt-runtime-XXXXXX");
  require(stage.isValid(), "Cannot prepare the AI folder");
  stage.setAutoRemove(true);
  const auto wheel = download(
      "https://files.pythonhosted.org/packages/88/ea/33814eb0ec96775eda4c1d30b0d86e91d7d2cd0d84c66d3915aef0e06fa3/"
      "onnxruntime_directml-1.24.4-cp312-cp312-win_amd64.whl",
      kDirectMlWheelBytes, "f2ecb68b7b7b259d2ef3112ae760149f9b5a1e7c0fbb73d539da6250a648a614", runtime_url_allowed, cancelled,
      stop, progress, QStringLiteral("Downloading ONNX Runtime with DirectML"));
  const auto select = [](const QString& name) {
    const auto base = name.section('/', -1);
    if (name.startsWith("onnxruntime/capi/")) {
      return base == "onnxruntime.dll" || base == "DirectML.dll" || base == "onnxruntime_providers_shared.dll";
    }
    return name == "onnxruntime/LICENSE" || name == "onnxruntime/ThirdPartyNotices.txt";
  };
  visit_runtime_archive(wheel, true, stop, select, [&](const QString& name, const QByteArray& data) {
    save(stage.filePath(name.section('/', -1)), data);
  });
  require(QFileInfo::exists(stage.filePath("onnxruntime.dll")) && QFileInfo::exists(stage.filePath("DirectML.dll")),
          "The DirectML runtime package is missing its libraries");
  stage.setAutoRemove(false);
  publish(stage.path(), multi_view_runtime_directory());
}
#endif

// Depth (AI) models need the shared runtime; camera tracking and voice models on Windows need only
// DirectML (the voice model runs on the CPU, which that smaller runtime also provides).
void install_runtime_for(const DepthAiModel& model, const std::atomic_bool& cancelled, std::stop_token stop,
                         const PackTransferProgress& progress) {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  if (depth_ai_model_is_camera_tracking(model) || depth_ai_model_is_voice(model)) {
    install_multi_view_runtime(cancelled, stop, progress);
    return;
  }
#else
  (void)model;
#endif
  install_runtime(cancelled, stop, progress);
}

QByteArray shipped_list() {
  initialize_depth_ai_resources();
  QFile file(":/vecto/ai/depth_models.json");
  require(file.open(QIODevice::ReadOnly), "The shipped model list is missing");
  return file.read(qint64(kMaximumListBytes));
}

QByteArray user_list_template(const QByteArray& shipped) {
  const auto models = QJsonDocument::fromJson(shipped).object().value("models");
  QJsonObject root;
  root.insert("about",
              "Add entries to models to list them in Vecto, or reuse an id to replace a shipped entry. "
              "Files must be https links on Hugging Face or GitHub, with their SHA-256 and size in bytes. "
              "Check each model's license yourself: you choose what you install here.");
  root.insert("models", QJsonArray{});
  root.insert("example_entries_are_ignored", models);
  return QJsonDocument(root).toJson(QJsonDocument::Indented);
}
} // namespace

std::uint64_t DepthAiModel::download_bytes() const noexcept {
  std::uint64_t total{};
  for (const auto& file : files) total += file.bytes;
  return total;
}

DepthAiModelList parse_depth_ai_models(const QByteArray& json, bool from_user_list) {
  DepthAiModelList list;
  QJsonParseError parse{};
  const auto document = QJsonDocument::fromJson(json, &parse);
  if (parse.error != QJsonParseError::NoError || !document.isObject()) {
    list.problem = QStringLiteral("The model list is not valid JSON: %1").arg(parse.errorString());
    return list;
  }
  QStringList problems;
  for (const auto& value : document.object().value("models").toArray()) {
    const auto entry = value.toObject();
    DepthAiModel model;
    model.id = entry.value("id").toString();
    model.name = entry.value("name").toString();
    model.family = entry.value("family").toString();
    model.license = entry.value("license").toString();
    model.license_url = entry.value("license_url").toString();
    model.source_url = entry.value("source_url").toString();
    model.from_user_list = from_user_list;
    for (const auto& file_value : entry.value("files").toArray()) {
      const auto file = file_value.toObject();
      const auto bytes = file.value("bytes").toDouble();
      model.files.push_back({file.value("role").toString(), file.value("url").toString(), file.value("sha256").toString().toLower(),
                             bytes > 0 ? std::uint64_t(bytes) : 0});
    }
    try {
      validate_entry(model);
      list.models.push_back(std::move(model));
    } catch (const std::exception& error) {
      const auto label = model.id.isEmpty() ? QStringLiteral("An entry") : QStringLiteral("\"%1\"").arg(model.id);
      problems.push_back(QStringLiteral("%1 was skipped: %2.").arg(label, QString::fromUtf8(error.what())));
    }
  }
  list.problem = problems.join(' ');
  return list;
}

QString depth_ai_user_list_path() {
  const auto path = storage() + "/depth_models.json";
  if (!QFileInfo::exists(path)) {
    QDir().mkpath(storage());
    save(path, user_list_template(shipped_list()));
  }
  return path;
}

DepthAiModelList depth_ai_models() {
  auto result = parse_depth_ai_models(shipped_list(), false);
  QFile user(storage() + "/depth_models.json");
  if (!user.exists()) return result;
  if (!user.open(QIODevice::ReadOnly) || user.size() > qint64(kMaximumListBytes)) {
    result.problem = QStringLiteral("The model list in your AI folder cannot be read.");
    return result;
  }
  auto extra = parse_depth_ai_models(user.readAll(), true);
  result.problem = extra.problem;
  for (auto& model : extra.models) {
    const auto existing = std::ranges::find(result.models, model.id, &DepthAiModel::id);
    if (existing != result.models.end()) *existing = std::move(model);
    else result.models.push_back(std::move(model));
  }
  return result;
}

bool depth_ai_model_is_installed(const QString& id) {
  return QFileInfo::exists(model_directory(id) + "/installed.json");
}

bool depth_ai_runtime_is_installed() {
  const auto release = runtime_release();
  return release && QFileInfo::exists(runtime_directory() + "/" + release->library) &&
      QFileInfo::exists(runtime_directory() + "/" + release->plugin_library);
}

std::uint64_t depth_ai_runtime_download_bytes() {
  const auto release = runtime_release();
  return !release || depth_ai_runtime_is_installed() ? 0 : release->archive_bytes + release->plugin_bytes;
}

bool depth_ai_model_is_multi_view(const DepthAiModel& model) {
  return model.family == kMultiViewFamily;
}

bool depth_ai_model_is_dense_matcher(const DepthAiModel& model) {
  return model.family == kDenseMatcherFamily;
}

bool depth_ai_model_is_feature_matcher(const DepthAiModel& model) {
  return model.family == kFeatureMatcherFamily;
}

bool depth_ai_model_is_camera_tracking(const DepthAiModel& model) {
  return depth_ai_model_is_multi_view(model) || depth_ai_model_is_dense_matcher(model) || depth_ai_model_is_feature_matcher(model);
}

bool depth_ai_model_is_voice(const DepthAiModel& model) {
  return model.family == kVoiceFamily;
}

std::optional<VoiceModelLocation> installed_voice_model() {
  for (const auto& model : depth_ai_models().models) {
    if (!depth_ai_model_is_voice(model) || !depth_ai_model_is_installed(model.id)) continue;
    VoiceModelLocation location;
    location.folder = model_directory(model.id);
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    if (!multi_view_runtime_installed()) return std::nullopt;
    location.runtime_library = multi_view_runtime_directory() + "/" + text(application::kMultiViewDmlRuntimeLibrary);
#else
    const auto release = runtime_release();
    if (!release || !depth_ai_runtime_is_installed()) return std::nullopt;
    location.runtime_library = runtime_directory() + "/" + release->library;
    location.plugin_library = runtime_directory() + "/" + release->plugin_library;
#endif
    return location;
  }
  return std::nullopt;
}

std::uint64_t depth_ai_multi_view_runtime_download_bytes() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  return multi_view_runtime_installed() ? 0 : kDirectMlWheelBytes;
#else
  return depth_ai_runtime_download_bytes();
#endif
}

void install_depth_ai_model(const DepthAiModel& model, const std::atomic_bool& cancelled, std::stop_token stop, PackTransferProgress progress) {
  validate_entry(model);
  install_runtime_for(model, cancelled, stop, progress);
  if (depth_ai_model_is_installed(model.id)) return;
  QDir().mkpath(storage() + "/depth-models");
  QTemporaryDir stage(storage() + "/depth-models/.stage-XXXXXX");
  require(stage.isValid(), "Cannot prepare the AI folder");
  QJsonObject receipt{{"id", model.id},           {"name", model.name},          {"family", model.family},
                      {"license", model.license}, {"source_url", model.source_url}};
  QJsonArray files;
  std::size_t index{};
  for (const auto& file : model.files) {
    const auto phase = QStringLiteral("Downloading %1 (%2/%3)").arg(model.name).arg(++index).arg(model.files.size());
    // VGGT and RoMa refer to their data files by name, voices are chosen by name; the others are named by role.
    const bool named = depth_ai_model_is_multi_view(model) || depth_ai_model_is_dense_matcher(model) || depth_ai_model_is_voice(model);
    const auto name = named ? url_file_name(file.url) : file.role + ".onnx";
    download_to(stage.filePath(name), file.url, file.bytes, file.sha256, model_url_allowed, cancelled, stop, progress, phase);
    files.append(QJsonObject{{"role", file.role}, {"url", file.url}, {"sha256", file.sha256}});
  }
  receipt.insert("files", files);
  save(stage.filePath("installed.json"), QJsonDocument(receipt).toJson());
  stage.setAutoRemove(false);
  publish(stage.path(), model_directory(model.id));
}

void remove_depth_ai_model(const QString& id) {
  require(core::valid_depth_ai_model_id(id.toStdString()), "Invalid model id");
  // Readers keep their open files: any running analysis ends first.
  application::configure_depth_ai({});
  QDir directory(model_directory(id));
  const bool removed = !directory.exists() || directory.removeRecursively();
  configure_depth_ai_from_storage();
  require(removed, "Cannot remove the model's files");
}

void configure_depth_ai_from_storage() {
  application::configure_depth_ai(application::scan_depth_ai_installation(storage().toStdU16String()));
}
} // namespace vecto::ui::windows
