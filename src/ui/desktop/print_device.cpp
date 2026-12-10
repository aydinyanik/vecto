#include "print_device.hpp"
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryFile>
#include <QtCore/QUrl>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto_desktop {
namespace {
QString command(const QString& executable, const QStringList& arguments, std::stop_token stop,
                bool submitting = false) {
#ifndef __linux__
  (void)executable;
  (void)arguments;
  (void)stop;
  (void)submitting;
  throw std::runtime_error("Printer submission is currently available on Linux; choose PDF");
#else
  QProcess process;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("LC_ALL", "C");
  process.setProcessEnvironment(environment);
  process.start(executable, arguments);
  if (!process.waitForStarted(1000))
    throw std::runtime_error("CUPS client tools are unavailable; install cups-client and cups-ipp-utils, or choose PDF");
  process.closeWriteChannel();
  QElapsedTimer deadline;
  deadline.start();
  QByteArray output, errors;
  while (process.state() != QProcess::NotRunning) {
    process.waitForFinished(40);
    output += process.readAllStandardOutput();
    errors += process.readAllStandardError();
    if (stop.stop_requested() || deadline.elapsed() > 10000 || output.size() + errors.size() > 4 * 1024 * 1024) {
      process.kill();
      process.waitForFinished(1000);
      if (submitting)
        throw PrintSubmissionUncertain("Submission status is unknown. Check the system queue before explicitly reprinting; Vecto will not retry.");
      throw std::runtime_error(stop.stop_requested() ? "Print operation cancelled"
          : "CUPS did not respond within its time or response limit");
    }
  }
  output += process.readAllStandardOutput();
  errors += process.readAllStandardError();
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    const auto detail = QString::fromUtf8(errors).trimmed().left(600);
    if (submitting)
      throw PrintSubmissionUncertain("Submission not confirmed; inspect the system queue. " + detail.toStdString());
    throw std::runtime_error("CUPS: " + detail.toStdString());
  }
  return QString::fromUtf8(output).trimmed();
#endif
}
void valid_name(const QString& name) {
  static const QRegularExpression syntax(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]{0,126}$"));
  if (!syntax.match(name).hasMatch()) throw std::runtime_error("Invalid CUPS destination or job identifier");
}
QJsonArray values(const QJsonValue& value) {
  return value.isArray() ? value.toArray() : QJsonArray{value};
}
QJsonValue first(const QJsonValue& value) {
  if (!value.isArray()) return value;
  const auto array = value.toArray();
  return array.isEmpty() ? QJsonValue{} : array.at(0);
}
}

PrintDevice describe_print_device(const QString& name, std::stop_token stop) {
  valid_name(name);
  QTemporaryFile request;
  if (!request.open()) throw std::runtime_error("Cannot stage the printer capability request");
  const QByteArray test = "{\nOPERATION Get-Printer-Attributes\nGROUP operation-attributes-tag\n"
      "ATTR charset attributes-charset utf-8\nATTR language attributes-natural-language en\n"
      "ATTR uri printer-uri $uri\nATTR keyword requested-attributes printer-name,printer-is-accepting-jobs,"
      "media-col-database,media-col-ready,media-default,print-color-mode-supported,document-format-supported,sides-supported\n"
      "STATUS successful-ok\n}\n";
  if (request.write(test) != test.size() || !request.flush())
    throw std::runtime_error("Cannot write the printer capability request");
  const auto uri = "ipp://localhost:631/printers/" + QString::fromLatin1(QUrl::toPercentEncoding(name));
  const auto response = command("ipptool", {"-j", "-T", "5", uri, request.fileName()}, stop);
  QJsonParseError error;
  const auto json = QJsonDocument::fromJson(response.toUtf8(), &error);
  if (error.error != QJsonParseError::NoError || !json.isArray())
    throw std::runtime_error("CUPS returned unreadable capabilities; no margins will be guessed");
  QJsonObject attributes;
  for (const auto& group : json.array()) {
    const auto object = group.toObject();
    if (object.value("group-tag").toString() == "printer-attributes-tag") attributes = object;
  }
  PrintDevice device;
  device.name = name;
  device.observed_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
  device.default_media = first(attributes.value("media-default")).toString();
  device.accepts_jobs = first(attributes.value("printer-is-accepting-jobs")).toBool();
  const auto formats = values(attributes.value("document-format-supported"));
  if (!formats.contains(QStringLiteral("application/pdf")))
    throw std::runtime_error("This CUPS queue does not advertise PDF input; use PDF handoff");
  const auto modes = values(attributes.value("print-color-mode-supported"));
  device.grayscale = modes.contains(QStringLiteral("monochrome"));
  device.color = modes.contains(QStringLiteral("color")) || modes.contains(QStringLiteral("auto"));
  for (const auto& side : values(attributes.value("sides-supported"))) {
    const auto keyword = side.toString();
    if (keyword == "one-sided" || keyword == "two-sided-long-edge" || keyword == "two-sided-short-edge")
      device.sides.push_back(keyword);
  }
  for (const auto& entry : values(attributes.value("media-col-database"))) {
    const auto media = entry.toObject();
    const auto size = first(media.value("media-size")).toObject();
    const auto id = first(media.value("media-size-name")).toString();
    if (id.isEmpty() || !size.contains("x-dimension") || !size.contains("y-dimension")) continue;
    bool complete = true;
    for (const auto* key : {"media-left-margin", "media-top-margin", "media-right-margin", "media-bottom-margin"})
      complete = complete && media.contains(key);
    if (!complete) continue;
    constexpr double points = 72.0 / 2540.0; // IPP: hundredths of a millimetre.
    vecto::application::PrintMedia m{id.toStdString(),
        first(size.value("x-dimension")).toDouble() * points,
        first(size.value("y-dimension")).toDouble() * points,
        first(media.value("media-left-margin")).toDouble() * points,
        first(media.value("media-top-margin")).toDouble() * points,
        first(media.value("media-right-margin")).toDouble() * points,
        first(media.value("media-bottom-margin")).toDouble() * points};
    // Borderless expansion is not established by this adapter.
    if (m.left == 0 && m.right == 0 && m.top == 0 && m.bottom == 0) continue;
    PrintStock stock;
    stock.media = m;
    stock.source = first(media.value("media-source")).toString();
    stock.type = first(media.value("media-type")).toString();
    stock.weight_gsm = first(media.value("media-weight-metric")).toInt();
    for (const auto& candidate : values(attributes.value("media-col-ready"))) {
      const auto ready = candidate.toObject();
      if (first(ready.value("media-size-name")).toString() == id &&
          first(ready.value("media-source")).toString() == stock.source &&
          first(ready.value("media-type")).toString() == stock.type)
        stock.ready = true;
    }
    device.stock.push_back(std::move(stock));
    const auto found = std::find_if(device.media.begin(), device.media.end(),
                                  [&](const auto& candidate) { return candidate.id == m.id; });
    if (found == device.media.end()) device.media.push_back(m);
    else {
      // Auto source: use the conservative common imageable area across trays.
      found->left = std::max(found->left, m.left);
      found->right = std::max(found->right, m.right);
      found->top = std::max(found->top, m.top);
      found->bottom = std::max(found->bottom, m.bottom);
    }
  }
  if (device.media.empty()) device.diagnostic = "No bordered media with reported dimensions and margins; choose PDF";
  else if (!device.accepts_jobs) device.diagnostic = "Printer is not accepting jobs";
  return device;
}

vecto::application::PrintMedia resolve_print_media(const PrintDevice& device, const QString& media,
                                                 const QString& source, const QString& type) {
  std::optional<vecto::application::PrintMedia> resolved;
  for (const auto& stock : device.stock) {
    if (QString::fromStdString(stock.media.id) != media ||
        (source != "auto" && stock.source != source) || (type != "auto" && stock.type != type)) continue;
    if (!resolved) resolved = stock.media;
    else {
      // Unspecified source/type can resolve to any matching advertised stock.
      // Use the common imageable area, never assume one tray's smaller margins.
      if (resolved->width != stock.media.width || resolved->height != stock.media.height)
        throw std::runtime_error("The printer reports inconsistent dimensions for this media");
      resolved->left = std::max(resolved->left, stock.media.left);
      resolved->top = std::max(resolved->top, stock.media.top);
      resolved->right = std::max(resolved->right, stock.media.right);
      resolved->bottom = std::max(resolved->bottom, stock.media.bottom);
    }
  }
  if (!resolved) throw std::runtime_error("The printer does not report this paper, tray and stock-type combination");
  return *resolved;
}

PrintDevices discover_print_devices(std::stop_token stop) {
  PrintDevices result;
  try {
    // -p lists configured queues; -e may also discover network destinations.
    const auto listing = command("lpstat", {"-h", "localhost:631", "-p"}, stop);
    QStringList names;
    const QRegularExpression configured(QStringLiteral("^printer ([^ ]+) "));
    for (const auto& line : listing.split('\n')) {
      const auto match = configured.match(line);
      if (match.hasMatch()) names.push_back(match.captured(1));
    }
    QString default_name;
    try { default_name = command("lpstat", {"-h", "localhost:631", "-d"}, stop).section(':', 1).trimmed(); }
    catch (const std::exception&) { /* No default does not hide configured queues. */ }
    for (const auto& name : names.mid(0, 64)) {
      PrintDevice device;
      try { device = describe_print_device(name.trimmed(), stop); }
      catch (const std::exception& e) {
        device.name = name.trimmed();
        device.diagnostic = QString::fromUtf8(e.what());
      }
      device.is_default = device.name == default_name;
      result.devices.push_back(std::move(device));
      if (stop.stop_requested()) break;
    }
    if (result.devices.empty()) result.diagnostic = "No configured CUPS printers. PDF is available.";
  } catch (const std::exception& e) { result.diagnostic = QString::fromUtf8(e.what()); }
  return result;
}

QString submit_print_device(const PrintDevice& device, const vecto::application::PrintSettings& settings,
                           bool grayscale, const QString& pdf, std::stop_token stop) {
  valid_name(device.name);
  const auto sides = QString::fromStdString(std::string(vecto::application::print_sides_name(settings.sides)));
  if (!device.sides.contains(sides))
    throw std::runtime_error("The printer does not report support for the requested sides mode");
  const auto media = QString::fromStdString(settings.media.id);
  const auto source = QString::fromStdString(settings.media_source);
  const auto type = QString::fromStdString(settings.media_type);
  static const QRegularExpression keyword(QStringLiteral("^[A-Za-z0-9_.-]{1,255}$"));
  if (!keyword.match(media).hasMatch() || !keyword.match(source).hasMatch() || !keyword.match(type).hasMatch())
    throw std::runtime_error("The printer returned an invalid media keyword");
  // Ask the queue about the complete combination; advertised independent options
  // alone do not prove this media supports the requested duplex/copy settings.
  QTemporaryFile validation;
  if (!validation.open()) throw std::runtime_error("Cannot stage printer job validation");
  const auto handling = settings.collate ? "separate-documents-collated-copies"
                                       : "separate-documents-uncollated-copies";
  QString media_request = "ATTR keyword media " + media + "\n";
  if (source != "auto" || type != "auto") {
    media_request = QStringLiteral("ATTR collection media-col {\nMEMBER collection media-size {\n"
        "MEMBER integer x-dimension %1\nMEMBER integer y-dimension %2\n}\n")
        .arg(static_cast<int>(std::lround(settings.media.width * 2540.0 / 72)))
        .arg(static_cast<int>(std::lround(settings.media.height * 2540.0 / 72)));
    if (source != "auto") media_request += "MEMBER keyword media-source " + source + "\n";
    if (type != "auto") media_request += "MEMBER keyword media-type " + type + "\n";
    media_request += "}\n";
  }
  const auto request = QStringLiteral("{\nOPERATION Validate-Job\nGROUP operation-attributes-tag\n"
      "ATTR charset attributes-charset utf-8\nATTR language attributes-natural-language en\n"
      "ATTR uri printer-uri $uri\nATTR boolean ipp-attribute-fidelity true\n"
      "ATTR mimeMediaType document-format application/pdf\nGROUP job-attributes-tag\n"
      "%1ATTR keyword sides %2\nATTR integer copies %3\n"
      "ATTR keyword multiple-document-handling %4\nATTR keyword print-color-mode %5\n"
      "ATTR enum orientation-requested %6\nSTATUS successful-ok\n}\n").arg(media_request, sides).arg(settings.copies)
      .arg(QString::fromLatin1(handling), grayscale ? "monochrome" : "color")
      .arg(settings.landscape ? 4 : 3).toUtf8();
  if (validation.write(request) != request.size() || !validation.flush())
    throw std::runtime_error("Cannot write printer job validation");
  const auto uri = "ipp://localhost:631/printers/" + QString::fromLatin1(QUrl::toPercentEncoding(device.name));
  (void)command("ipptool", {"-j", "-T", "5", uri, validation.fileName()}, stop);
  if (stop.stop_requested()) throw std::runtime_error("Print cancelled before submission");
  QStringList arguments{"-h", "localhost:631", "-d", device.name,
      "-n", QString::number(settings.copies), "-t", "Vecto",
      "-o", "media=" + QString::fromStdString(settings.media.id),
      "-o", "media-source=" + source, "-o", "fit-to-page=false",
      "-o", "sides=" + sides, "-o", "number-up=1", "-o", "print-scaling=none",
      "-o", "scaling=100", "-o", settings.landscape ? "orientation-requested=4" : "orientation-requested=3",
      "-o", "outputorder=normal",
      "-o", "job-sheets=none,none", "-o", settings.collate ? "Collate=True" : "Collate=False",
      "-o", "mirror=false",
      "-o", grayscale ? "print-color-mode=monochrome" : "print-color-mode=color"};
  if (type != "auto") arguments.append({"-o", "media-type=" + type});
  arguments.append({"--", pdf});
  const auto response = command("lp", arguments, stop, true);
  const QRegularExpression pattern(QStringLiteral("request id is ([A-Za-z0-9_.-]+-[0-9]+)"));
  const auto match = pattern.match(response);
  if (!match.hasMatch())
    throw PrintSubmissionUncertain("Submission status unknown: CUPS returned no job ID. Check the system queue; do not automatically retry.");
  return match.captured(1);
}
QString print_device_status(const QString& job, std::stop_token stop) {
  valid_name(job);
  const auto pending = command("lpstat", {"-h", "localhost:631", "-W", "not-completed", "-o", job}, stop);
  return pending.isEmpty() ? "No longer pending in CUPS; physical completion is unverified" : pending;
}
void cancel_print_device(const QString& job, std::stop_token stop) {
  valid_name(job);
  (void)command("cancel", {"-h", "localhost:631", job}, stop);
}
}  // namespace vecto_desktop
