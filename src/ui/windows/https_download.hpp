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
  // Validators and naming headers (Data Sources, docs/features/data-sources.md 4.2).
  QString etag;
  QString last_modified;
  QString content_disposition;
  QString retry_after;
  // The address the response came from after redirects, or the target of a refused redirect.
  QString final_url;
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
  // A conditional request answered 304 Not Modified: success without a body.
  [[nodiscard]] bool not_modified() const noexcept { return ok() && status == 304; }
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
  // Conditional request validators; a 304 answer is then a success without a body.
  QString if_none_match;
  QString if_modified_since;
  // Plain http:// for local feeds; otherwise only https is requested.
  bool allow_http{false};
  // Per-phase timeout (resolve, connect, send, receive).
  int timeout_ms{15000};
};
// Synchronous adapter: callers run this on their existing disposable worker.
[[nodiscard]] HttpResult bounded_https_get(const HttpsRequest&, std::uint64_t maximum_bytes,
    const std::atomic_bool& canceled, HttpProgress progress = {});
}  // namespace vecto::ui::windows
