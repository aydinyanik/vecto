#include "data_source_url.hpp"

#include "https_download.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>

#include <algorithm>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

// Interactive polling answers faster than the asset downloads' 15 s per phase.
constexpr int kDataTimeoutMilliseconds = 10000;

}  // namespace

DataUrlFetch fetch_data_url(const core::DataSourceIntent& source, const DataUrlValidators& validators, bool detect,
                            const std::atomic_bool& canceled) {
  DataUrlFetch fetch;
  fetch.format = source.format;
  fetch.load.source = source.id;
  fetch.load.options = core::data_parse_options(source);
  const auto url = source.url;
  const auto address = core::data_url_fetch_address(url);
  HttpsRequest request;
  request.url = QString::fromStdString(address);
  request.accept = source.format == core::DataFormat::json
      ? QStringLiteral("application/json, */*;q=0.5")
      : QStringLiteral("text/csv, text/tab-separated-values, application/json;q=0.9, text/plain;q=0.9, */*;q=0.5");
  request.user_agent = QStringLiteral("Vecto Data/1.0");
  request.allowed_url = [url, address](const QString& candidate) {
    const auto text = candidate.toStdString();
    return text == address || core::data_url_redirect_allowed(url, text);
  };
  request.if_none_match = validators.etag;
  request.if_modified_since = validators.last_modified;
  request.allow_http = address.starts_with("http://");
  request.timeout_ms = kDataTimeoutMilliseconds;
  auto result = bounded_https_get(request, core::kDataSourceMaxBytes, canceled);

  const auto body = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(result.bytes.constData()),
                                                  static_cast<std::size_t>(result.bytes.size()));
  core::DataUrlResponse response;
  response.status = result.status;
  response.content_type = result.content_type.toStdString();
  response.final_url = result.final_url.toStdString();
  response.error = result.error.toStdString();
  response.body = body;
  fetch.outcome = core::classify_data_response(url, response);
  fetch.retry_after = core::data_retry_after(result.retry_after.toStdString());
  fetch.name = core::data_url_disposition_name(result.content_disposition.toStdString());

  switch (fetch.outcome) {
    case core::DataUrlOutcome::data: {
      fetch.validators = {result.etag, result.last_modified};
      std::vector<std::uint8_t> bytes(body.begin(), body.end());
      if (detect) {
        auto record = source;
        if (const auto format = core::data_format_from_content_type(response.content_type)) record.format = *format;
        fetch.load = core::detect_new_data_source(record, std::move(bytes));
        fetch.format = fetch.load.options.format;
      } else {
        fetch.load = core::parse_data_source_load(source, core::make_data_source_bytes(std::move(bytes)));
      }
      break;
    }
    case core::DataUrlOutcome::unchanged:
      // A 304 may omit the validators; the ones sent stay current.
      fetch.validators = {result.etag.isEmpty() ? validators.etag : result.etag,
                          result.last_modified.isEmpty() ? validators.last_modified : result.last_modified};
      fetch.load.unchanged = true;
      break;
    case core::DataUrlOutcome::private_sheet:
    case core::DataUrlOutcome::sign_in:
    case core::DataUrlOutcome::web_page:
    case core::DataUrlOutcome::failed:
      fetch.validators = validators;
      fetch.load.error = core::data_url_message(fetch.outcome, response);
      fetch.load.offline = fetch.outcome == core::DataUrlOutcome::failed;
      break;
  }
  return fetch;
}

void add_data_url(QObject* context, core::EditorServices& editor, const QString& text,
                  std::function<void(const core::ActionResult&, const core::Uuid&)> done) {
  std::string error;
  core::DataSourceIntent record;
  record.url = core::normalize_data_url(text.toStdString(), &error);
  if (record.url.empty()) {
    done({false, error}, {});
    return;
  }
  record.format = core::data_format_from_url(record.url);
  const auto& document = editor.session.document();
  if (const auto* existing = document.data.find_location(core::data_source_location_key(record))) {
    done({true, {}}, existing->id);
    return;
  }
  const auto opened = document.id();
  const auto session = editor.session.document_session_generation();
  QThreadPool::globalInstance()->start([guard = QPointer<QObject>(context), &editor, record, opened, session,
                                        done = std::move(done)] {
    const std::atomic_bool canceled{false};
    auto result = fetch_data_url(record, {}, true, canceled);
    // Delivered on the application thread; dropped when the asking widget is gone.
    QMetaObject::invokeMethod(qApp, [guard, &editor, record, result = std::move(result), opened, session, done]() mutable {
      if (!guard) return;
      if (editor.session.document().id() != opened || editor.session.document_session_generation() != session) {
        done({false, "Another document opened while the address was read"}, {});
        return;
      }
      if (result.failed()) {
        done({false, result.load.error}, {});
        return;
      }
      auto added = record;
      added.format = result.format;
      added.name = result.name;
      core::Uuid created;
      const auto outcome = editor.data_sources.add_loaded(std::move(added), std::move(result.load), &created);
      done(outcome, created);
    }, Qt::QueuedConnection);
  });
}

}  // namespace vecto::ui::windows
