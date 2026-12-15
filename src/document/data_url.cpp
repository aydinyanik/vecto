// URL Data Sources and shared Google Sheets (docs/features/data-sources.md 4.2, 4.3).
#include "vecto/core/data_url.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace vecto::core {
namespace {

constexpr std::size_t kMaxUrl = 8192;
constexpr std::string_view kSheetHost = "docs.google.com";
constexpr std::string_view kSheetPath = "/spreadsheets/d/";
constexpr std::string_view kSignInHost = "accounts.google.com";

char lower(char c) noexcept { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

std::string lowercase(std::string_view text) {
  std::string result(text);
  std::ranges::transform(result, result.begin(), lower);
  return result;
}

bool starts_with_folded(std::string_view text, std::string_view prefix) {
  if (text.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i)
    if (lower(text[i]) != prefix[i]) return false;
  return true;
}

std::string_view trimmed(std::string_view text) {
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!text.empty() && space(text.front())) text.remove_prefix(1);
  while (!text.empty() && space(text.back())) text.remove_suffix(1);
  return text;
}

// The parts of an absolute URL: lowercase scheme, the authority, and the rest (path, query, fragment).
struct UrlParts {
  std::string scheme;
  std::string_view authority;
  std::string_view rest;
};

std::optional<UrlParts> split(std::string_view url) {
  const auto colon = url.find("://");
  if (colon == std::string_view::npos || colon == 0) return std::nullopt;
  UrlParts parts;
  parts.scheme = lowercase(url.substr(0, colon));
  const auto after = url.substr(colon + 3);
  const auto end = after.find_first_of("/?#");
  parts.authority = after.substr(0, end);
  parts.rest = end == std::string_view::npos ? std::string_view{} : after.substr(end);
  return parts;
}

// The authority's host, lowercase and without the port; empty when it carries a user name.
std::string host_of(std::string_view authority) {
  if (authority.find('@') != std::string_view::npos) return {};
  if (authority.starts_with('[')) {
    const auto close = authority.find(']');
    return close == std::string_view::npos ? std::string{} : lowercase(authority.substr(0, close + 1));
  }
  return lowercase(authority.substr(0, authority.find(':')));
}

std::string_view path_of(std::string_view rest) { return rest.substr(0, rest.find_first_of("?#")); }

// The value of `key` in a query or fragment ("a=1&gid=5").
std::string parameter(std::string_view list, std::string_view key) {
  while (!list.empty()) {
    const auto amp = list.find('&');
    const auto item = list.substr(0, amp);
    if (item.size() > key.size() && item.starts_with(key) && item[key.size()] == '=') return std::string(item.substr(key.size() + 1));
    if (amp == std::string_view::npos) break;
    list.remove_prefix(amp + 1);
  }
  return {};
}

bool sheet_id_char(char c) noexcept { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; }

int hex_value(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string percent_decoded(std::string_view text) {
  std::string result;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const int high = hex_value(text[i + 1]);
      const int low = hex_value(text[i + 2]);
      if (high >= 0 && low >= 0) {
        result.push_back(static_cast<char>(high * 16 + low));
        i += 2;
        continue;
      }
    }
    result.push_back(text[i]);
  }
  return result;
}

// One Content-Disposition parameter's value (quoted or a token), or nullopt when absent.
std::optional<std::string> disposition_parameter(std::string_view header, std::string_view key) {
  const auto folded = lowercase(header);
  std::size_t at = 0;
  while (at < header.size()) {
    const auto found = folded.find(key, at);
    if (found == std::string::npos) return std::nullopt;
    const bool boundary = found == 0 || header[found - 1] == ';' || header[found - 1] == ' ';
    at = found + key.size();
    if (!boundary) continue;
    auto value = trimmed(header.substr(at));
    if (value.starts_with('"')) {
      std::string text;
      for (std::size_t i = 1; i < value.size() && value[i] != '"'; ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) ++i;
        text.push_back(value[i]);
      }
      return text;
    }
    return std::string(trimmed(value.substr(0, value.find(';'))));
  }
  return std::nullopt;
}

bool looks_like_html(std::span<const std::uint8_t> body) {
  std::string_view text(reinterpret_cast<const char*>(body.data()), std::min<std::size_t>(body.size(), 512));
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  text = trimmed(text);
  return starts_with_folded(text, "<!doctype html") || starts_with_folded(text, "<html") ||
         starts_with_folded(text, "<head");
}

}  // namespace

std::optional<GoogleSheetLink> google_sheet_link(std::string_view url) {
  const auto parts = split(trimmed(url));
  if (!parts || (parts->scheme != "https" && parts->scheme != "http") || host_of(parts->authority) != kSheetHost)
    return std::nullopt;
  const auto path = path_of(parts->rest);
  if (!path.starts_with(kSheetPath)) return std::nullopt;
  const auto tail = path.substr(kSheetPath.size());
  const auto id = tail.substr(0, tail.find('/'));
  if (id.empty() || id == "e" || !std::ranges::all_of(id, sheet_id_char)) return std::nullopt;
  GoogleSheetLink link;
  link.id = std::string(id);
  // The tab: `#gid=` in the fragment, else `gid=` in the query.
  const auto fragment_at = parts->rest.find('#');
  const auto before_fragment = parts->rest.substr(0, fragment_at);
  const auto query_at = before_fragment.find('?');
  if (fragment_at != std::string_view::npos) link.gid = parameter(parts->rest.substr(fragment_at + 1), "gid");
  if (link.gid.empty() && query_at != std::string_view::npos)
    link.gid = parameter(before_fragment.substr(query_at + 1), "gid");
  if (!std::ranges::all_of(link.gid, [](char c) { return c >= '0' && c <= '9'; })) link.gid.clear();
  return link;
}

bool google_published_link(std::string_view url) {
  const auto parts = split(trimmed(url));
  return parts && host_of(parts->authority) == kSheetHost && path_of(parts->rest).starts_with("/spreadsheets/d/e/");
}

bool data_url_is_sheet(std::string_view url) { return google_sheet_link(url).has_value(); }

std::string normalize_data_url(std::string_view text, std::string* error) {
  const auto fail = [&](const char* message) {
    if (error) *error = message;
    return std::string{};
  };
  const auto url = trimmed(text);
  if (url.empty()) return fail("Enter a web address");
  if (url.size() > kMaxUrl || !valid_utf8(url)) return fail("The address is too long or not valid text");
  if (std::ranges::any_of(url, [](char c) { return static_cast<unsigned char>(c) <= ' '; }))
    return fail("The address contains spaces");
  const auto parts = split(url);
  if (!parts || (parts->scheme != "https" && parts->scheme != "http"))
    return fail("Only http:// and https:// addresses can be data sources");
  if (parts->authority.find('@') != std::string_view::npos)
    return fail("Addresses with a user name or password are not supported");
  if (host_of(parts->authority).empty()) return fail("The address has no host");
  return parts->scheme + "://" + std::string(url.substr(url.find("://") + 3));
}

std::string data_url_fetch_address(std::string_view url) {
  const auto sheet = google_sheet_link(url);
  if (!sheet) return std::string(trimmed(url));
  auto address = "https://docs.google.com/spreadsheets/d/" + sheet->id + "/export?format=csv";
  if (!sheet->gid.empty()) address += "&gid=" + sheet->gid;
  return address;
}

std::string data_url_host(std::string_view url) {
  const auto parts = split(trimmed(url));
  return parts ? host_of(parts->authority) : std::string{};
}

bool data_url_redirect_allowed(std::string_view url, std::string_view candidate) {
  const auto from = split(trimmed(url));
  const auto to = split(trimmed(candidate));
  if (!from || !to || (to->scheme != "https" && to->scheme != "http")) return false;
  if (from->scheme == "https" && to->scheme == "http") return false;
  const auto host = host_of(to->authority);
  if (host.empty()) return false;
  if (!data_url_is_sheet(url)) return true;
  return host == kSheetHost || host == "googleusercontent.com" || host.ends_with(".googleusercontent.com");
}

std::string data_url_disposition_name(std::string_view header) {
  std::string name;
  if (auto extended = disposition_parameter(header, "filename*=")) {
    // RFC 5987: charset'language'percent-encoded.
    const auto quote = extended->find('\'');
    const auto second = quote == std::string::npos ? std::string::npos : extended->find('\'', quote + 1);
    if (second != std::string::npos && lowercase(extended->substr(0, quote)) == "utf-8")
      name = percent_decoded(std::string_view(*extended).substr(second + 1));
  }
  if (name.empty())
    if (auto plain = disposition_parameter(header, "filename=")) name = std::move(*plain);
  if (const auto slash = name.find_last_of("/\\"); slash != std::string::npos) name.erase(0, slash + 1);
  if (const auto dot = name.find_last_of('.'); dot != std::string::npos && dot > 0) name.resize(dot);
  name = std::string(trimmed(name));
  if (name.size() > 256 || !valid_utf8(name)) return {};
  return name;
}

std::optional<DataFormat> data_format_from_content_type(std::string_view content_type) noexcept {
  const auto type = trimmed(content_type.substr(0, content_type.find(';')));
  if (starts_with_folded(type, "text/csv") && type.size() == 8) return DataFormat::csv;
  if (starts_with_folded(type, "text/tab-separated-values") && type.size() == 25) return DataFormat::tsv;
  const auto folded = lowercase(type);
  if (folded == "application/json" || folded == "text/json" || (folded.starts_with("application/") && folded.ends_with("+json")))
    return DataFormat::json;
  return std::nullopt;
}

DataFormat data_format_from_url(std::string_view url) {
  const auto parts = split(trimmed(url));
  return parts ? data_format_from_path(path_of(parts->rest)) : DataFormat::csv;
}

std::optional<double> data_retry_after(std::string_view header) {
  const auto value = trimmed(header);
  if (value.empty() || value.size() > 9 || !std::ranges::all_of(value, [](char c) { return c >= '0' && c <= '9'; }))
    return std::nullopt;
  double seconds = 0;
  for (const char c : value) seconds = seconds * 10 + (c - '0');
  return seconds;
}

DataUrlOutcome classify_data_response(std::string_view url, const DataUrlResponse& response) {
  const bool sheet = data_url_is_sheet(url);
  const auto refused = sheet ? DataUrlOutcome::private_sheet : DataUrlOutcome::sign_in;
  // A sign-in redirect is refused by the downloader; its target is still reported.
  if (data_url_host(response.final_url) == kSignInHost) return refused;
  if (response.status == 401 || response.status == 403) return refused;
  if (response.status == 304) return DataUrlOutcome::unchanged;
  if (!response.error.empty() || response.status < 200 || response.status >= 300) return DataUrlOutcome::failed;
  if (response.content_type == "text/html" || looks_like_html(response.body))
    return sheet ? DataUrlOutcome::private_sheet : DataUrlOutcome::web_page;
  return DataUrlOutcome::data;
}

std::string data_url_message(DataUrlOutcome outcome, const DataUrlResponse& response) {
  switch (outcome) {
    case DataUrlOutcome::data:
    case DataUrlOutcome::unchanged: return {};
    case DataUrlOutcome::private_sheet: return std::string(kDataPrivateSheetMessage);
    case DataUrlOutcome::sign_in:
      return "This address needs sign-in. Vecto stores no passwords; use an address anyone can open.";
    case DataUrlOutcome::web_page: return "The address returned a web page, not CSV or TSV data.";
    case DataUrlOutcome::failed: break;
  }
  if (response.status == 429) return "The server asked Vecto to wait (HTTP 429).";
  if (response.status == 404) return "The server has no data at this address (HTTP 404).";
  if (response.status >= 400) return "The server answered HTTP " + std::to_string(response.status) + ".";
  if (!response.error.empty()) return "Could not load the address: " + response.error;
  return "Could not load the address.";
}

double data_poll_delay(const DataSourceIntent& source, int failures, std::optional<double> retry_after) {
  auto base = std::isfinite(source.poll_seconds) ? std::max(source.poll_seconds, kDataSourcePollMinimum) : kDataSourcePollDefault;
  if (data_url_is_sheet(source.url)) base = std::max(base, kDataSheetPollMinimum);
  auto delay = base;
  if (failures > 0) {
    const auto backed = base * std::pow(2.0, std::min(failures, 16));
    delay = std::max(base, std::min(backed, kDataBackoffMaximum));
  }
  if (retry_after && std::isfinite(*retry_after)) delay = std::max(delay, std::min(*retry_after, kDataRetryAfterMaximum));
  return delay;
}

}  // namespace vecto::core
