#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

namespace vecto::ui::windows {
struct HttpResult {
  QByteArray bytes;
  QString content_type;
  QString error;
  int status{};
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
};
using HttpProgress = std::function<void(std::uint64_t, std::optional<std::uint64_t>)>;
struct HttpsRequest {
  QString url;
  QString accept;
  QString user_agent;
  std::function<bool(const QString&)> allowed_url;
  // Receives a successful response's body in pieces instead of HttpResult::bytes, so a large download
  // (an AI model) goes to disk rather than memory; returning false aborts the transfer.
  std::function<bool(const char* data, std::size_t size)> sink;
};
// Synchronous adapter: callers run this on their existing disposable worker.
[[nodiscard]] HttpResult bounded_https_get(const HttpsRequest&, std::uint64_t maximum_bytes,
    const std::atomic_bool& canceled, HttpProgress progress = {});
}  // namespace vecto::ui::windows
