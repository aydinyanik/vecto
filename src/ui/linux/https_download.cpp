#include "../windows/https_download.hpp"

#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <algorithm>
#include <limits>
#include <memory>

namespace vecto::ui::windows {
HttpResult bounded_https_get(const HttpsRequest& options, std::uint64_t maximum_bytes,
    const std::atomic_bool& canceled, HttpProgress progress) {
  HttpResult result;
  if (!options.allowed_url || !options.allowed_url(options.url)) {
    result.error = QStringLiteral("The provider attempted an unsafe request."); return result;
  }
  QNetworkAccessManager manager;
  QString current = options.url;
  for (int redirects = 0; redirects <= 2; ++redirects) {
    if (canceled.load()) {
      result.error = QStringLiteral("The transfer was canceled."); return result;
    }
    const QUrl address(current);
    if (address.scheme() != QStringLiteral("https") &&
        !(options.allow_http && address.scheme() == QStringLiteral("http"))) {
      result.error = QStringLiteral("The provider attempted an unsafe request."); return result;
    }
    QNetworkRequest request{address};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(options.timeout_ms);
    request.setRawHeader("User-Agent", options.user_agent.toUtf8());
    request.setRawHeader("Accept", options.accept.toUtf8());
    if (!options.if_none_match.isEmpty()) request.setRawHeader("If-None-Match", options.if_none_match.toUtf8());
    if (!options.if_modified_since.isEmpty())
      request.setRawHeader("If-Modified-Since", options.if_modified_since.toUtf8());
    std::unique_ptr<QNetworkReply> reply(manager.get(request));
    reply->setReadBufferSize(64 * 1024);
    QEventLoop loop;
    QTimer cancellation;
    cancellation.setInterval(50);
    QByteArray bytes;
    std::uint64_t received{};
    std::optional<std::uint64_t> total;
    auto drain = [&] {
      const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
      bool valid = false;
      const auto size = length.toULongLong(&valid);
      if (valid) total = size;
      if (total && *total > maximum_bytes) {
        result.error = QStringLiteral("The provider response exceeded the allowed size.");
        reply->abort(); return;
      }
      // A sink takes only a successful response's body; a redirect's body stays in memory, unused.
      const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      const bool in_memory = !options.sink || status < 200 || status >= 300;
      while (reply->bytesAvailable() > 0) {
        const QByteArray part = reply->read(64 * 1024);
        if (received + static_cast<std::uint64_t>(part.size()) > maximum_bytes ||
            (in_memory && bytes.size() > std::numeric_limits<int>::max() - part.size())) {
          result.error = QStringLiteral("The provider response exceeded the allowed size.");
          reply->abort(); return;
        }
        if (in_memory) {
          bytes += part;
        } else if (!options.sink(part.constData(), static_cast<std::size_t>(part.size()))) {
          result.error = QStringLiteral("The download could not be saved.");
          reply->abort(); return;
        }
        received += static_cast<std::uint64_t>(part.size());
        if (progress) progress(received, total);
      }
    };
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&cancellation, &QTimer::timeout, &loop, [&] {
      if (canceled.load()) {
        result.error = QStringLiteral("The transfer was canceled."); reply->abort();
      }
    });
    cancellation.start();
    if (!reply->isFinished()) loop.exec();
    if (!result.error.isEmpty()) return result;
    drain();
    if (!result.error.isEmpty()) return result;
    result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    result.final_url = current;
    // Validators and naming headers (docs/features/data-sources.md 4.2).
    result.etag = QString::fromLatin1(reply->rawHeader("ETag")).trimmed();
    result.last_modified = QString::fromLatin1(reply->rawHeader("Last-Modified")).trimmed();
    result.content_disposition = QString::fromUtf8(reply->rawHeader("Content-Disposition")).trimmed();
    result.retry_after = QString::fromLatin1(reply->rawHeader("Retry-After")).trimmed();
    if (result.status == 304) return result;  // Not Modified: the caller's copy is current.
    if (result.status >= 300 && result.status < 400) {
      if (redirects == 2) {
        result.error = QStringLiteral("The provider redirected too many times."); return result;
      }
      const QString redirected = QUrl(current).resolved(
          reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl()).toString(QUrl::FullyEncoded);
      if (!options.allowed_url(redirected)) {
        result.final_url = redirected;
        result.error = QStringLiteral("The provider attempted an unsafe redirect."); return result;
      }
      current = redirected; continue;
    }
    if (result.status < 200 || result.status >= 300) {
      result.error = result.status == 404 ? QStringLiteral("The requested asset is no longer available.")
          : result.status == 429 ? QStringLiteral("The provider rate limit was reached. Try again later.")
          : result.status >= 500 ? QStringLiteral("The provider is temporarily unavailable.")
          : result.status == 0 ? QStringLiteral("The secure provider connection failed.")
          : QStringLiteral("The provider rejected the request (HTTP %1).").arg(result.status);
      return result;
    }
    if (reply->error() != QNetworkReply::NoError) {
      result.error = QStringLiteral("The provider response could not be read completely."); return result;
    }
    result.content_type = reply->header(QNetworkRequest::ContentTypeHeader).toString()
        .section(u';', 0, 0).trimmed().toLower();
    if (total && received != *total) {
      result.error = QStringLiteral("The provider response was incomplete."); return result;
    }
    result.bytes = std::move(bytes); return result;
  }
  result.error = QStringLiteral("The provider request failed."); return result;
}
}  // namespace vecto::ui::windows
