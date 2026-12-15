#include "https_download.hpp"

#include <QtCore/QUrl>

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string>

namespace vecto::ui::windows {
namespace {

class InternetHandle {
 public:
  InternetHandle() = default;
  explicit InternetHandle(HINTERNET value) : value_(value) {}
  ~InternetHandle() { if (value_) WinHttpCloseHandle(value_); }
  InternetHandle(const InternetHandle&) = delete;
  InternetHandle& operator=(const InternetHandle&) = delete;
  [[nodiscard]] HINTERNET get() const noexcept { return value_; }
  [[nodiscard]] explicit operator bool() const noexcept { return value_ != nullptr; }
 private:
  HINTERNET value_{};
};

QString windows_error(QString message) {
  return message + QStringLiteral(" (Windows error %1)").arg(GetLastError());
}

QString header_string(HINTERNET request, DWORD query) {
  DWORD bytes = 0;
  WinHttpQueryHeaders(request, query, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &bytes,
                      WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes < sizeof(wchar_t)) return {};
  std::wstring value(bytes / sizeof(wchar_t), L'\0');
  if (!WinHttpQueryHeaders(request, query, WINHTTP_HEADER_NAME_BY_INDEX, value.data(),
                           &bytes, WINHTTP_NO_HEADER_INDEX)) return {};
  value.resize(bytes / sizeof(wchar_t));
  while (!value.empty() && value.back() == L'\0') value.pop_back();
  return QString::fromStdWString(value).trimmed();
}

std::optional<std::uint64_t> content_length(HINTERNET request) {
  const QString value = header_string(request, WINHTTP_QUERY_CONTENT_LENGTH);
  if (value.isEmpty()) return std::nullopt;
  bool ok = false;
  const auto result = value.toULongLong(&ok);
  return ok ? std::optional<std::uint64_t>{result} : std::nullopt;
}

// The validators and naming headers of a response (docs/features/data-sources.md 4.2).
void read_headers(HINTERNET request, HttpResult& result) {
  result.etag = header_string(request, WINHTTP_QUERY_ETAG);
  result.last_modified = header_string(request, WINHTTP_QUERY_LAST_MODIFIED);
  result.content_disposition = header_string(request, WINHTTP_QUERY_CONTENT_DISPOSITION);
  result.retry_after = header_string(request, WINHTTP_QUERY_RETRY_AFTER);
}

}  // namespace

HttpResult bounded_https_get(const HttpsRequest& options, std::uint64_t maximum_bytes,
                             const std::atomic_bool& canceled, HttpProgress progress) {
  HttpResult result;
  if (!options.allowed_url || !options.allowed_url(options.url)) {
    result.error = QStringLiteral("The provider attempted an unsafe request.");
    return result;
  }
  InternetHandle session(WinHttpOpen(reinterpret_cast<LPCWSTR>(options.user_agent.utf16()),
      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session) {
    result.error = windows_error(QStringLiteral("The network session could not be opened."));
    return result;
  }
  WinHttpSetTimeouts(session.get(), options.timeout_ms, options.timeout_ms, options.timeout_ms, options.timeout_ms);
  QString current = options.url;
  for (int redirects = 0; redirects <= 2; ++redirects) {
    if (canceled.load()) { result.error = QStringLiteral("The transfer was canceled."); return result; }
    const QUrl url(current);
    const bool secure = url.scheme() == QStringLiteral("https");
    if (!secure && !(options.allow_http && url.scheme() == QStringLiteral("http"))) {
      result.error = QStringLiteral("The provider attempted an unsafe request.");
      return result;
    }
    InternetHandle connection(WinHttpConnect(session.get(),
        reinterpret_cast<LPCWSTR>(url.host().utf16()),
        static_cast<INTERNET_PORT>(url.port(secure ? 443 : 80)), 0));
    if (!connection) { result.error = windows_error(QStringLiteral("The provider could not be reached.")); return result; }
    QString target = url.path(QUrl::FullyEncoded);
    const QString query = url.query(QUrl::FullyEncoded);
    if (!query.isEmpty()) target += u'?' + query;
    InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET",
        reinterpret_cast<LPCWSTR>(target.utf16()), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
    if (!request) { result.error = windows_error(QStringLiteral("The provider request could not be created.")); return result; }
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy,
                     sizeof(redirect_policy));
    QString headers = "Accept: " + options.accept + "\r\n";
    if (!options.if_none_match.isEmpty()) headers += "If-None-Match: " + options.if_none_match + "\r\n";
    if (!options.if_modified_since.isEmpty()) headers += "If-Modified-Since: " + options.if_modified_since + "\r\n";
    if (!WinHttpSendRequest(request.get(), reinterpret_cast<LPCWSTR>(headers.utf16()), static_cast<DWORD>(-1L),
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
      result.error = canceled.load() ? QStringLiteral("The transfer was canceled.")
          : windows_error(QStringLiteral("The provider request failed."));
      return result;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE |
        WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
        WINHTTP_NO_HEADER_INDEX);
    result.status = static_cast<int>(status);
    result.final_url = current;
    read_headers(request.get(), result);
    if (status == 304) return result;  // Not Modified: the caller's copy is current.
    if (status >= 300 && status < 400) {
      if (redirects == 2) { result.error = QStringLiteral("The provider redirected too many times."); return result; }
      const QString location = header_string(request.get(), WINHTTP_QUERY_LOCATION);
      const QString redirected = url.resolved(QUrl(location)).toString(QUrl::FullyEncoded);
      if (!options.allowed_url(redirected)) {
        result.final_url = redirected;
        result.error = QStringLiteral("The provider attempted an unsafe redirect."); return result;
      }
      current = redirected;
      continue;
    }
    if (status < 200 || status >= 300) {
      result.error = status == 404 ? QStringLiteral("The requested asset is no longer available.")
          : status == 429 ? QStringLiteral("The provider rate limit was reached. Try again later.")
          : status >= 500 ? QStringLiteral("The provider is temporarily unavailable.")
          : QStringLiteral("The provider rejected the request (HTTP %1).").arg(status);
      return result;
    }
    const auto total = content_length(request.get());
    if (total && *total > maximum_bytes) {
      result.error = QStringLiteral("The provider response exceeded the allowed size."); return result;
    }
    result.content_type = header_string(request.get(), WINHTTP_QUERY_CONTENT_TYPE)
        .section(u';', 0, 0).trimmed().toLower();
    QByteArray bytes;
    std::uint64_t received{};
    std::array<char, 64 * 1024> buffer{};
    for (;;) {
      if (canceled.load()) { result.error = QStringLiteral("The transfer was canceled."); return result; }
      DWORD available = 0;
      if (!WinHttpQueryDataAvailable(request.get(), &available)) {
        result.error = windows_error(QStringLiteral("The provider response could not be read.")); return result;
      }
      if (available == 0) break;
      while (available > 0) {
        const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(buffer.size()));
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), wanted, &read) || read == 0) {
          result.error = windows_error(QStringLiteral("The provider response was incomplete.")); return result;
        }
        // Kept in memory, a body is limited to what QByteArray's int-sized callers can take.
        const bool in_memory = !options.sink;
        if (received + read > maximum_bytes ||
            (in_memory && bytes.size() > std::numeric_limits<int>::max() - static_cast<int>(read))) {
          result.error = QStringLiteral("The provider response exceeded the allowed size."); return result;
        }
        if (in_memory) {
          bytes.append(buffer.data(), static_cast<qsizetype>(read));
        } else if (!options.sink(buffer.data(), read)) {
          result.error = QStringLiteral("The download could not be saved."); return result;
        }
        received += read;
        available -= read;
        if (progress) progress(received, total);
      }
    }
    if (total && received != *total) {
      result.error = QStringLiteral("The provider response was incomplete."); return result;
    }
    result.bytes = std::move(bytes);
    return result;
  }
  result.error = QStringLiteral("The provider request failed.");
  return result;
}

}  // namespace vecto::ui::windows
