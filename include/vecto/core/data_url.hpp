#pragma once
// URL Data Sources and shared Google Sheets (docs/features/data-sources.md 4.2, 4.3), the
// framework-free part: link recognition, the address actually fetched, the allowed redirect
// hosts, the reading of a response (data, unchanged, private sheet, failure) and the polling
// delay with its backoff. The desktop downloader does the transfer (ui/windows/https_download).
#include "vecto/core/data_format.hpp"
#include "vecto/core/data_source.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace vecto::core {

// Polling (4.2, 4.3): Google Sheets poll at most every 30 s so Google does not throttle the user;
// failures back off ×2 up to 5 minutes.
inline constexpr double kDataSheetPollMinimum = 30.0;
inline constexpr double kDataBackoffMaximum = 300.0;
inline constexpr double kDataRetryAfterMaximum = 3600.0;

// A Google Sheets share or edit link (`https://docs.google.com/spreadsheets/d/<id>/edit#gid=<gid>`).
// `gid` is empty when the link names no tab (the export then gives the first tab).
struct GoogleSheetLink final {
  std::string id;
  std::string gid;
};
// The sheet a share or edit link names. Published-to-web links (`/d/e/2PACX…/pub`) are not
// recognized: they are fetched as plain URLs.
[[nodiscard]] std::optional<GoogleSheetLink> google_sheet_link(std::string_view url);
// Whether `url` is a Google Sheets published-to-web link (fetched as a plain URL; it can lag
// several minutes behind edits).
[[nodiscard]] bool google_published_link(std::string_view url);
// Whether the source is fetched as a Google Sheet (a share or edit link).
[[nodiscard]] bool data_url_is_sheet(std::string_view url);

// Checks and tidies a typed or pasted address: surrounding spaces are removed; only http and
// https with a host and no user name or password are accepted. Empty with `error` otherwise.
[[nodiscard]] std::string normalize_data_url(std::string_view text, std::string* error = nullptr);
// The address fetched for a source: a sheet's CSV export of the linked tab, otherwise the URL.
[[nodiscard]] std::string data_url_fetch_address(std::string_view url);
// The lowercase host of an http(s) address; empty when it has none.
[[nodiscard]] std::string data_url_host(std::string_view url);
// Whether the source at `url` may follow a redirect to `candidate`: http(s) only, never from
// https down to http, and for sheets only to Google's own hosts (docs.google.com and
// *.googleusercontent.com, the export's download host).
[[nodiscard]] bool data_url_redirect_allowed(std::string_view url, std::string_view candidate);

// The name in a Content-Disposition header without its extension ("City Population - Sheet1.csv"
// becomes "City Population - Sheet1"); `filename*` (UTF-8, percent-encoded) wins over `filename`.
[[nodiscard]] std::string data_url_disposition_name(std::string_view header);
// The format a response's content type names (text/csv, text/tab-separated-values), if any.
[[nodiscard]] std::optional<DataFormat> data_format_from_content_type(std::string_view content_type) noexcept;
// The format an address's file extension names (before the query); CSV when it names none.
[[nodiscard]] DataFormat data_format_from_url(std::string_view url);
// A Retry-After header in seconds (the delay form; dates are not used).
[[nodiscard]] std::optional<double> data_retry_after(std::string_view header);

// What a fetch brought (4.2, 4.3).
enum class DataUrlOutcome : std::uint8_t {
  data,           // New bytes to parse.
  unchanged,      // 304 Not Modified.
  private_sheet,  // A sheet that is not shared as "Anyone with the link".
  sign_in,        // Another address that needs sign-in (401, 403, or a sign-in page).
  web_page,       // A web page instead of CSV or TSV data.
  failed,         // Unreachable, timed out or an HTTP error: Offline, the last data kept.
};
struct DataUrlResponse final {
  int status{};               // 0 when no response arrived.
  std::string content_type;   // Lowercase, without parameters.
  std::string final_url;      // After redirects, or the refused redirect's target.
  std::string error;          // The transfer's error text; empty on success.
  std::span<const std::uint8_t> body;  // The start of the body is enough.
};
[[nodiscard]] DataUrlOutcome classify_data_response(std::string_view url, const DataUrlResponse&);
// The message shown for an outcome other than data and unchanged.
inline constexpr std::string_view kDataPrivateSheetMessage =
    "This sheet is private. Share it as Anyone with the link.";
[[nodiscard]] std::string data_url_message(DataUrlOutcome, const DataUrlResponse&);

// Seconds until the next poll of an Always On URL source: its poll time (at least 10 s for sheets),
// doubled for each failure in a row up to 5 minutes; a Retry-After delay is honored.
[[nodiscard]] double data_poll_delay(const DataSourceIntent&, int failures, std::optional<double> retry_after = {});

}  // namespace vecto::core
