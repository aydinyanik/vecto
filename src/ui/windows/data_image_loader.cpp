// Images named by Data Source cells (docs/features/data-sources.md 6.4).
#include "data_image_loader.hpp"

#include "https_download.hpp"
#include "image_link_job.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "vecto/core/references.hpp"

#include <QtCore/QUrl>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr std::uint64_t kMaximumDownloadBytes = 64ULL * 1024 * 1024;
constexpr std::size_t kKeptDownloadBytes = 256ULL * 1024 * 1024;
constexpr int kDownloadTimeoutMilliseconds = 30000;

using Bytes = std::shared_ptr<const std::vector<std::uint8_t>>;

struct Downloads final {
  std::mutex mutex;
  std::unordered_map<std::string, Bytes> kept;
  std::size_t size{};

  Bytes find(const std::string& address) {
    const std::scoped_lock lock(mutex);
    const auto found = kept.find(address);
    return found == kept.end() ? nullptr : found->second;
  }

  void keep(const std::string& address, Bytes bytes) {
    const std::scoped_lock lock(mutex);
    if (size + bytes->size() > kKeptDownloadBytes) return;
    const auto added = bytes->size();
    if (kept.emplace(address, std::move(bytes)).second) size += added;
  }
};

bool secure(const QString& address) {
  const QUrl url(address);
  return url.isValid() && url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0 && !url.host().isEmpty();
}

// The downloaded bytes of an address, or why there are none.
Bytes download(const std::string& address, std::stop_token stop, core::DataImageLoad& failure) {
  HttpsRequest request;
  request.url = QString::fromStdString(address);
  if (!secure(request.url)) {
    failure.message = "Only https:// image addresses are supported: " + address;
    return nullptr;
  }
  request.accept = QStringLiteral("image/*, */*;q=0.5");
  request.user_agent = QStringLiteral("Vecto Data/1.0");
  request.allowed_url = [](const QString& candidate) { return secure(candidate); };
  request.timeout_ms = kDownloadTimeoutMilliseconds;
  std::atomic_bool canceled{};
  const std::stop_callback cancel(stop, [&] { canceled = true; });
  core::interaction_trace("DATA_IMAGE", "download %s", address.c_str());
  const auto result = bounded_https_get(request, kMaximumDownloadBytes, canceled);
  if (!result.ok() || result.bytes.isEmpty()) {
    failure.missing = result.status == 404 || result.status == 410;
    failure.message = "The image could not be downloaded: " + address;
    return nullptr;
  }
  const auto* data = reinterpret_cast<const std::uint8_t*>(result.bytes.constData());
  return std::make_shared<const std::vector<std::uint8_t>>(data, data + result.bytes.size());
}

}  // namespace

core::DataImageDecoder make_data_image_decoder() {
  return [downloads = std::make_shared<Downloads>()](const std::string& file, std::stop_token stop) {
    core::DataImageLoad load;
    if (file.find("://") == std::string::npos) {
      core::interaction_trace("DATA_IMAGE", "decode %s", file.c_str());
      load.pixels = ImageLinkJob::decode_still(core::reference_file_path(file), stop);
      return load;
    }
    auto bytes = downloads->find(file);
    if (!bytes) {
      bytes = download(file, stop, load);
      if (!bytes) return load;
      downloads->keep(file, bytes);
    }
    core::interaction_trace("DATA_IMAGE", "decode %s", file.c_str());
    load.pixels = ImageLinkJob::decode_still(*bytes, QUrl(QString::fromStdString(file)).fileName().toStdString(), stop);
    return load;
  };
}

}  // namespace vecto::ui::windows
