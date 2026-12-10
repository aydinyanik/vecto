#include "asset_tag_download.hpp"
#include "asset_tag_model.hpp"
#include "asset_pack_archive.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUrl>
#include <array>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
constexpr std::uint64_t model_bytes = 63267466;
const QString model_sha = "03e61be280fb24114facd87a1e1e6b2b654aad49845686da2f930c72740914aa";
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void check(std::stop_token stop) { if (stop.stop_requested()) throw std::runtime_error("AI download cancelled"); }
bool allowed(const QString& value) {
  const QUrl url(value, QUrl::StrictMode);
  const auto host = url.host().toLower();
  return url.isValid() && url.scheme() == "https" && url.userInfo().isEmpty() &&
      (url.port(-1) == -1 || url.port() == 443) &&
      (host == "huggingface.co" || host.endsWith(".huggingface.co") || host.endsWith(".hf.co") ||
       host == "github.com" || host.endsWith(".githubusercontent.com"));
}
QByteArray download(const QString& url, std::uint64_t size, const QString& sha, const std::atomic_bool& cancelled,
    std::stop_token stop, const PackTransferProgress& progress, const QString& phase) {
  check(stop);
  auto response = bounded_https_get({url, "application/octet-stream", "Vecto Optional AI/1.0", allowed}, size, cancelled,
      [&](auto complete, auto total) { if (progress) progress(phase, complete, total); });
  if (!response.ok()) throw std::runtime_error(response.error.toStdString());
  check(stop);
  require(static_cast<std::uint64_t>(response.bytes.size()) == size &&
      QCryptographicHash::hash(response.bytes, QCryptographicHash::Sha256).toHex() == sha.toLatin1(),
      "The AI download failed its size/SHA-256 check; retry the download");
  return response.bytes;
}
void write(const QString& path, const QByteArray& bytes) {
  QSaveFile file(path);
  require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(), "Cannot save the AI download");
}
void publish(const QString& stage, const QString& destination) {
  // Downloads are immutable/versioned. A complete existing component remains live.
  require(!QFileInfo::exists(destination), "This AI component is already installed; remove it before reinstalling");
  require(QDir().rename(stage, destination), "Cannot publish the AI component");
}
QString runtime_directory(const QString& storage) { return storage + "/runtime-1.23.2"; }
QJsonArray runtime_files(const QString& storage) {
  QFile file(runtime_directory(storage) + "/installed.json");
  require(file.open(QIODevice::ReadOnly) && file.size() <= 65536, "Optional runtime is incomplete; reinstall it");
  const auto doc = QJsonDocument::fromJson(file.readAll());
  require(doc.isArray() && !doc.array().isEmpty(), "Invalid optional-runtime receipt");
  return doc.array();
}
}  // namespace

TagRuntimeRelease tag_runtime_release() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  return {"onnxruntime-win-x64-1.23.2.zip", "0b38df9af21834e41e73d602d90db5cb06dbd1ca618948b8f1d66d607ac9f3cd", 78127794};
#elif defined(__APPLE__) && defined(__aarch64__)
  return {"onnxruntime-osx-arm64-1.23.2.tgz", "b4d513ab2b26f088c66891dbbc1408166708773d7cc4163de7bdca0e9bbb7856", 9999931};
#elif defined(__APPLE__) && defined(__x86_64__)
  return {"onnxruntime-osx-x86_64-1.23.2.tgz", "d10359e16347b57d9959f7e80a225a5b4a66ed7d7e007274a15cae86836485a6", 11676322};
#elif defined(__linux__) && defined(__x86_64__)
  return {"onnxruntime-linux-x64-1.23.2.tgz", "1fa4dcaef22f6f7d5cd81b28c2800414350c10116f5fdd46a2160082551c5f9b", 8309231};
#else
  throw std::runtime_error("The optional AI runtime is not packaged for this platform");
#endif
}
bool tag_runtime_installed(const QString& storage) {
  return QFileInfo::exists(tag_runtime_library(storage)) && QFileInfo::exists(runtime_directory(storage) + "/installed.json");
}
void verify_tag_runtime(const QString& storage, std::stop_token stop) {
  for (const auto& item : runtime_files(storage)) {
    const auto file = item.toObject();
    const auto name = file.value("name").toString();
    require(!name.isEmpty() && !name.contains('/') && !name.contains('\\') && !name.contains(':') && name != "..", "Invalid runtime filename");
    require(tag_file_hash(runtime_directory(storage) + '/' + name, stop) == file.value("sha256").toString().toLatin1(),
        "Optional runtime files have changed; reinstall the runtime");
  }
}
void install_tag_components(const QString& storage, bool builtin, const std::atomic_bool& cancelled,
    std::stop_token stop, PackTransferProgress progress) {
  require(QDir().mkpath(storage), "Cannot create optional AI storage");
  if (!tag_runtime_installed(storage)) {
    const auto release = tag_runtime_release();
    QTemporaryDir stage(storage + "/.runtime-XXXXXX");
    require(stage.isValid(), "Cannot stage optional runtime");
    const auto bytes = download("https://github.com/microsoft/onnxruntime/releases/download/v1.23.2/" + release.name,
        release.bytes, release.sha256, cancelled, stop, progress, "Downloading ONNX Runtime");
    QJsonArray receipt;
    const auto library_name = QFileInfo(tag_runtime_library(storage)).fileName();
    bool library_found{}, license_found{};
    const auto select = [&](const QString& name) {
      const auto base = name.section('/', -1);
      return base == library_name || base == "libonnxruntime_providers_shared.so" || base == "onnxruntime_providers_shared.dll" ||
          base == "libonnxruntime_providers_shared.dylib" || base == "LICENSE" || base == "ThirdPartyNotices.txt";
    };
    visit_runtime_archive(bytes, release.name.endsWith(".zip"), stop, select, [&](const auto& name, const auto& data) {
      check(stop);
      const auto base = name.section('/', -1);
      require(!QFileInfo::exists(stage.filePath(base)), "Duplicate runtime archive filename");
      write(stage.filePath(base), data);
      receipt.append(QJsonObject{{"name", base}, {"sha256", QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}});
      library_found = library_found || base == library_name; license_found = license_found || base == "LICENSE";
    });
    require(library_found && license_found, "The runtime archive is missing its library or license");
    write(stage.filePath("installed.json"), QJsonDocument(receipt).toJson());
    check(stop); publish(stage.path(), runtime_directory(storage));
  }
  verify_tag_runtime(storage, stop);
  if (builtin && !QFileInfo::exists(storage + "/siglip2-base-q4/model.json")) {
    QTemporaryDir stage(storage + "/.model-XXXXXX");
    require(stage.isValid(), "Cannot stage optional model");
    const auto bytes = download("https://huggingface.co/onnx-community/siglip2-base-patch16-224-ONNX/resolve/"
        "ba1f3b0843f24bc5417d38e19c37b287d719b2f4/onnx/vision_model_q4.onnx", model_bytes, model_sha,
        cancelled, stop, progress, "Downloading SigLIP2 Base Q4");
    write(stage.filePath("model.onnx"), bytes);
    write_builtin_tag_metadata(stage.path());
    check(stop); publish(stage.path(), storage + "/siglip2-base-q4");
  }
}
QString matte_segmentation_model_directory(const QString& storage) { return storage + "/sam2.1-hiera-small"; }
bool matte_segmentation_model_installed(const QString& storage) {
  return tag_runtime_installed(storage) && QFileInfo::exists(matte_segmentation_model_directory(storage) + "/installed.json");
}
void install_matte_segmentation_model(const QString& storage, const std::atomic_bool& cancelled, std::stop_token stop,
    PackTransferProgress progress) {
  install_tag_components(storage, false, cancelled, stop, progress);
  if (matte_segmentation_model_installed(storage)) return;
  struct File { const char* name; std::uint64_t bytes; const char* sha256; };
  // SAM 2.1 Small as float32 ONNX: float16 runs several times slower on this runtime's CPU kernels.
  constexpr std::array<File, 4> files{{
      {"vision_encoder.onnx", 467440, "aacf1f7137bb6fffcf6bf166abcfabe28f57a76059254f3fb611c4a64a208119"},
      {"vision_encoder.onnx_data", 162476288, "260fd1f0a34e72a3dc79a739e563b4facc0ba75504818b433a1f808e66637456"},
      {"prompt_encoder_mask_decoder.onnx", 213114, "079c59b261f723ff5c6a125e69b0170a957b21c58738c28d2b0394ecd0587d7f"},
      {"prompt_encoder_mask_decoder.onnx_data", 20958208, "f9e59a584ab8ced21fa812c211bc01084204db1c9e92a5ef4fb3a49972b4e864"}}};
  QTemporaryDir stage(storage + "/.model-XXXXXX");
  require(stage.isValid(), "Cannot stage optional model");
  QJsonArray receipt;
  for (std::size_t i = 0; i < files.size(); ++i) {
    const auto& file = files[i];
    const auto bytes = download(QStringLiteral("https://huggingface.co/onnx-community/sam2.1-hiera-small-ONNX/resolve/"
        "a7df49d8de14b9d2e4504d1687b0d568f905fd8d/onnx/") + file.name, file.bytes, QString::fromLatin1(file.sha256),
        cancelled, stop, progress, QStringLiteral("Downloading SAM 2.1 Small (%1/%2)").arg(i + 1).arg(files.size()));
    write(stage.filePath(file.name), bytes);
    receipt.append(QJsonObject{{"name", file.name}, {"sha256", file.sha256}});
  }
  write(stage.filePath("MODEL-LICENSE.txt"), "SAM 2.1 Hiera Small (facebook/sam2.1-hiera-small), Copyright Meta Platforms, Inc.\n"
      "Licensed under the Apache License, Version 2.0: https://www.apache.org/licenses/LICENSE-2.0\n"
      "ONNX export: https://huggingface.co/onnx-community/sam2.1-hiera-small-ONNX\n");
  write(stage.filePath("installed.json"), QJsonDocument(receipt).toJson());
  check(stop); publish(stage.path(), matte_segmentation_model_directory(storage));
}
QString tracking_mask_model_directory(const QString& storage) { return storage + "/tracking-masks-1"; }
bool tracking_mask_models_installed(const QString& storage) {
  return matte_segmentation_model_installed(storage) && QFileInfo::exists(tracking_mask_model_directory(storage) + "/installed.json");
}
void install_tracking_mask_models(const QString& storage, const std::atomic_bool& cancelled, std::stop_token stop,
    PackTransferProgress progress) {
  // SAM 2.1 Small segments the detected subjects; the runtime comes with it.
  install_matte_segmentation_model(storage, cancelled, stop, progress);
  if (tracking_mask_models_installed(storage)) return;
  struct File { const char* name; const char* url; std::uint64_t bytes; const char* sha256; const char* label; };
  // float32 models: float16 runs several times slower on this runtime's CPU kernels.
  constexpr std::array<File, 2> files{{
      {"detector.onnx", "https://huggingface.co/onnx-community/dfine_s_coco-ONNX/resolve/"
          "a3cf03147a9b86c78475139115c8ac142577352d/onnx/model.onnx", 41535197,
          "cd8a49a945feda6d28c6304ae8ae85c2759ba1d78a5a83a22c5ce8db82ef7238", "D-FINE S"},
      {"sky.onnx", "https://huggingface.co/JianyuanWang/skyseg/resolve/"
          "3ba8c6df1d9ba9ff26f637c7ba9568ac11a9aa7f/skyseg.onnx", 175997079,
          "ab9c34c64c3d821220a2886a4a06da4642ffa14d5b30e8d5339056a089aa1d39", "Sky Segmentation"}}};
  QTemporaryDir stage(storage + "/.model-XXXXXX");
  require(stage.isValid(), "Cannot stage optional model");
  QJsonArray receipt;
  for (std::size_t i = 0; i < files.size(); ++i) {
    const auto& file = files[i];
    const auto bytes = download(QString::fromLatin1(file.url), file.bytes, QString::fromLatin1(file.sha256), cancelled, stop, progress,
        QStringLiteral("Downloading %1 (%2/%3)").arg(QString::fromLatin1(file.label)).arg(i + 1).arg(files.size()));
    write(stage.filePath(file.name), bytes);
    receipt.append(QJsonObject{{"name", file.name}, {"sha256", file.sha256}});
  }
  write(stage.filePath("MODEL-LICENSE.txt"),
      "D-FINE S (ustc-community/dfine-small-coco), Licensed under the Apache License, Version 2.0: "
      "https://www.apache.org/licenses/LICENSE-2.0\n"
      "ONNX export: https://huggingface.co/onnx-community/dfine_s_coco-ONNX\n\n"
      "Sky segmentation (U2-Net, https://github.com/xiongzhu666/Sky-Segmentation-and-Post-processing), MIT License\n"
      "ONNX file: https://huggingface.co/JianyuanWang/skyseg\n");
  write(stage.filePath("installed.json"), QJsonDocument(receipt).toJson());
  check(stop); publish(stage.path(), tracking_mask_model_directory(storage));
}
void remove_builtin_tag_model(const QString& storage) {
  const auto directory = storage + "/siglip2-base-q4";
  if (QFileInfo::exists(directory)) require(QDir(directory).removeRecursively(), "Cannot remove the downloaded model");
}
}  // namespace vecto::ui::windows
