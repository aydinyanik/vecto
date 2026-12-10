#include "print_controller.hpp"
#include "print_device.hpp"
#include "print_settings.hpp"
#include "print_presets.hpp"
#include "print_provenance.hpp"
#include "../../application/pdf_output_job.hpp"
#include "../../application/print_labels.hpp"
#include "../../renderer/output_preview.hpp"
#include "../../renderer/skia_output.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/application/print_plan.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/canonical_path.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtWidgets/QWidget>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <map>
#include <thread>
#include <fstream>

namespace vecto_desktop {
using namespace vecto;
namespace {
QString text(const std::string& value) { return QString::fromStdString(value); }
QString artifact_digest(const QString& path, std::stop_token stop) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read retained print artifact");
  QCryptographicHash hash(QCryptographicHash::Sha256);
  while (!file.atEnd()) {
    if (stop.stop_requested()) throw std::runtime_error("Print artifact verification cancelled");
    const auto bytes = file.read(1024 * 1024);
    if (bytes.isEmpty() && file.error() != QFileDevice::NoError)
      throw std::runtime_error("Cannot read retained print artifact");
    hash.addData(bytes);
  }
  return QString::fromLatin1(hash.result().toHex());
}
QJsonObject media_json(const application::PrintMedia& m) {
  return {{"id", text(m.id)}, {"width_pt", m.width}, {"height_pt", m.height},
          {"left_pt", m.left}, {"top_pt", m.top}, {"right_pt", m.right}, {"bottom_pt", m.bottom}};
}
QString required(const QJsonObject& p, const QString& name) {
  const auto value = p.value(name);
  if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 4096)
    throw std::runtime_error(("Missing or invalid " + name).toStdString());
  return value.toString();
}
double numeric(const QJsonObject& p, const QString& name, double fallback) {
  if (!p.contains(name)) return fallback;
  if (!p.value(name).isDouble() || !std::isfinite(p.value(name).toDouble()))
    throw std::runtime_error(("Expected finite number: " + name).toStdString());
  return p.value(name).toDouble();
}
bool flag(const QJsonObject& p, const QString& name, bool fallback) {
  if (!p.contains(name)) return fallback;
  if (!p.value(name).isBool()) throw std::runtime_error(("Expected Boolean: " + name).toStdString());
  return p.value(name).toBool();
}
std::vector<application::PrintMedia> pdf_media() {
  return {{"A4", 210 * 72.0 / 25.4, 297 * 72.0 / 25.4},
          {"A3", 297 * 72.0 / 25.4, 420 * 72.0 / 25.4},
          {"Letter", 612, 792}, {"Legal", 612, 1008}};
}
QPainterPath annotation_path(const core::CanonicalPath& path) {
  QPainterPath result;
  result.setFillRule(path.fill_rule == core::FillRule::even_odd ? Qt::OddEvenFill : Qt::WindingFill);
  for (const auto& element : path.elements) {
    const auto& p = element.points;
    switch (element.verb) {
      case core::PathVerb::move: result.moveTo(p[0].x, p[0].y); break;
      case core::PathVerb::line: result.lineTo(p[0].x, p[0].y); break;
      case core::PathVerb::quadratic: result.quadTo(p[0].x, p[0].y, p[1].x, p[1].y); break;
      case core::PathVerb::cubic: result.cubicTo(p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y); break;
      case core::PathVerb::close: result.closeSubpath(); break;
    }
  }
  return result;
}
}

struct PrintController::Impl final {
  struct Job final {
    QString id, state{"rendering"}, diagnostic, os_job, destination;
    QString artifact_sha256, reprint_of;
    QString test_of;
    unsigned test_sheet{};
    QString captured_at{QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)};
    qint64 artifact_bytes{};
    application::PrintSettings settings;
    PrintDevice device;
    bool printer{}, grayscale{};
    bool accepted{};
    std::uint64_t revision{}, session{};
    std::int64_t frame{};
    std::vector<application::PrintPlacement> sheets;
    std::vector<application::OutputBatchFile> files;
    QJsonArray findings;
    QJsonObject parameters;
    QJsonObject provenance;
    QImage preview;
    std::map<std::string, QImage> preview_sources;
    int preview_page{-1};
    std::shared_ptr<QTemporaryDir> directory;
    QString pdf;
    unsigned side_count() const {
      return application::print_side_count(sheets.back().sheet_index + 1, settings.sides);
    }
  };
  core::EditorServices& editor;
  QTimer timer;
  std::jthread worker;
  std::atomic<bool> finished{true};
  std::atomic<unsigned> progress{};
  bool busy{};
  bool superseded{};
  QString operation;
  PrintDevices devices;
  std::shared_ptr<Job> current;
  std::atomic<std::shared_ptr<const PrintPreview>> published_preview;
  QJsonArray history;
  QJsonArray presets;
  QString presets_error, preset_result;
  QJsonObject validated_settings;
  QJsonObject window_settings;
  std::uint64_t window_session{};
  QElapsedTimer retained;

  explicit Impl(core::EditorServices& e) : editor(e) { refresh_presets(); }
  void refresh_presets() {
    try {
      presets = print_presets();
      presets_error.clear();
    } catch (const std::exception& e) {
      presets_error = QString::fromUtf8(e.what());
    }
  }
  void preset(const QJsonObject& p) {
    const auto action = required(p, "kind");
    auto parameters = p;
    if (action == "save") {
      if (!current || required(p, "job") != current->id ||
          (current->state != "ready" && current->state != "saved" && current->state != "submitted"))
        throw std::runtime_error("Prepare a valid job before saving its portable layout settings");
      parameters.insert("settings", portable_print_settings(current->settings));
    }
    preset_result = edit_print_preset(action, parameters);
    refresh_presets();
  }
  void prepare_preset(const QJsonObject& p) {
    auto settings = find_print_preset(required(p, "preset")).value("settings").toObject();
    if (p.contains("overrides") && !p.value("overrides").isObject())
      throw std::runtime_error("Preset overrides must be a settings object");
    const auto overrides = p.value("overrides").toObject();
    for (auto it = overrides.begin(); it != overrides.end(); ++it) settings.insert(it.key(), it.value());
    settings.insert("artboards", p.value("artboards"));
    prepare(settings);
  }
  ~Impl() {
    worker.request_stop();
    if (worker.joinable()) worker.join();
  }
  void poll() {
    if (!busy && current && current->directory && retained.isValid() && retained.elapsed() > 600000) {
      current->files.clear();
      for (auto& placement : current->sheets) placement.label_path.reset();
      current->directory.reset();
      if (current->state == "ready") current->state = "expired";
      current->diagnostic = "The ten-minute artifact retention expired. The job report remains available.";
    }
    if (!busy || !finished.load()) return;
    worker.join();
    busy = false;
    if (operation == "preparing") {
      retained.start();
      if (current && current->state == "ready") {
        validated_settings = current->parameters;
        validated_settings.remove("artboards");
        validated_settings.remove("frame");
      }
    }
    if (current && operation != "refresh") {
      // Superseded preparation retains only this bounded capture set so the next
      // layout can reuse it. Explicit cancellation still releases its resources.
      if (current->state != "ready" && !superseded) {
        current->files.clear();
        for (auto& placement : current->sheets) placement.label_path.reset();
      }
      if (superseded) retained.start();
    }
  }
  template<class Work>
  void start(QString name, Work work) {
    poll();
    if (busy) throw std::runtime_error("A print operation is active; wait or cancel it first");
    operation = std::move(name);
    superseded = false;
    progress = 0;
    finished = false;
    busy = true;
    worker = std::jthread([this, work = std::move(work)](std::stop_token stop) {
      try { work(stop); }
      catch (const PrintSubmissionUncertain& e) {
        if (current) {
          current->state = "submission_unknown";
          current->diagnostic = QString::fromUtf8(e.what());
        }
      }
      catch (const std::exception& e) {
        if (current && operation != "refresh") {
          current->state = stop.stop_requested() ? "cancelled" : "failed";
          current->diagnostic = QString::fromUtf8(e.what());
        } else devices.diagnostic = QString::fromUtf8(e.what());
      }
      finished = true;
    });
  }
  QJsonObject job_json() const {
    if (!current) return {};
    // While a worker owns the job, report only immutable identity and atomics.
    if (busy) return {{"id", current->id}, {"status", operation}, {"completed_pages", int(progress.load())}};
    const auto& job = *current;
    QJsonArray sheets;
    QJsonArray items;
    unsigned sheet_index = 0;
    for (const auto& p : job.sheets) {
      if (p.sheet_index != sheet_index) {
        sheets.append(QJsonObject{{"items", items}});
        items = {};
        sheet_index = p.sheet_index;
      }
      const auto& t = p.page_to_sheet;
      items.append(QJsonObject{{"artboard", text(p.source.artboard)}, {"scale", p.scale},
          {"blank", p.blank}, {"source_page", p.blank ? QJsonValue{} : QJsonValue(int(p.source_index + 1))},
          {"signature", int(p.signature_index + 1)}, {"creep_offset_pt", p.content_offset_x * p.scale},
          {"tile", int(p.tile_number)}, {"tile_count", int(p.tile_count)},
          {"tile_row", int(p.tile_row)}, {"tile_column", int(p.tile_column)},
          {"tile_rows", int(p.tile_rows)}, {"tile_columns", int(p.tile_columns)}, {"tile_label", text(p.tile_label)},
          {"tile_window", QJsonArray{p.tile_window.x, p.tile_window.y, p.tile_window.width, p.tile_window.height}},
          {"rotated", p.rotated}, {"clipped", p.clipped}, {"width_pt", p.source.width},
          {"height_pt", p.source.height}, {"bleed_pt", p.bleed},
          {"cell", QJsonArray{p.cell.x, p.cell.y, p.cell.width, p.cell.height}},
          {"transform", QJsonArray{t.a, t.b, t.c, t.d, t.tx, t.ty}}});
    }
    if (!items.isEmpty()) sheets.append(QJsonObject{{"items", items}});
    QJsonArray ordered;
    const bool duplex = job.settings.sides != application::PrintSides::one_sided;
    for (unsigned side = 0; side < job.side_count(); ++side) {
      const auto source = application::print_side_index(side, static_cast<unsigned>(sheets.size()),
          1, true, job.settings.reverse_order, job.settings.sides);
      auto record = source ? sheets[static_cast<qsizetype>(*source)].toObject()
                           : QJsonObject{{"items", QJsonArray{}}};
      const auto side_items = record.value("items").toArray();
      record.insert("blank", !source.has_value() || std::all_of(side_items.begin(), side_items.end(),
          [](const auto& value) { return value.toObject().value("blank").toBool(); }));
      record.insert("physical_sheet", static_cast<int>(side / (duplex ? 2 : 1) + 1));
      record.insert("face", duplex && side % 2 ? "back" : "front");
      record.insert("source_side", source ? QJsonValue(static_cast<int>(*source)) : QJsonValue{});
      ordered.append(record);
    }
    sheets = ordered;
    return {{"id", job.id}, {"status", job.state}, {"diagnostic", job.diagnostic},
        {"os_job", job.os_job}, {"destination", job.destination}, {"frame", double(job.frame)},
        {"revision", QString::number(job.revision)}, {"session", QString::number(job.session)},
        {"sheets", sheets}, {"media", media_json(job.sheets.front().media)},
        {"landscape", job.settings.landscape},
        {"copies", int(job.settings.copies)}, {"item_count", int(job.sheets.size())},
        {"added_blank_pages", static_cast<int>(std::count_if(job.sheets.begin(), job.sheets.end(),
            [](const auto& placement) { return placement.blank; }))},
        {"physical_sheets", int(sheets.size() / (duplex ? 2 : 1) * job.settings.copies)},
        {"output_sides", int(sheets.size() * job.settings.copies)},
        {"sides", text(std::string(application::print_sides_name(job.settings.sides)))},
        {"media_source", text(job.settings.media_source)}, {"media_type", text(job.settings.media_type)},
        {"collate", job.settings.collate}, {"reverse_order", job.settings.reverse_order},
        {"findings", job.findings}, {"capabilities_observed_at", job.device.observed_at},
        {"warnings_accepted", job.accepted},
        {"captured_at", job.captured_at}, {"reprint_of", job.reprint_of},
        {"test_of", job.test_of}, {"test_sheet", int(job.test_sheet)},
        {"provenance", job.provenance},
        {"artifact", QJsonObject{{"sha256", job.artifact_sha256},
            {"bytes", QString::number(job.artifact_bytes)}, {"format", "application/pdf"}}},
        {"printer", job.printer ? job.device.name : QString{}},
        {"settings", QJsonObject{{"scaling", job.settings.scaling == application::PrintScale::actual ? "actual" :
            job.settings.scaling == application::PrintScale::fit ? "fit" :
            job.settings.scaling == application::PrintScale::custom ? "custom" : "shrink"},
            {"layout", job.settings.booklet ? "booklet" : job.settings.paired_cards ? "paired_cards" : job.settings.poster ? "poster" : "grid"},
            {"poster_overlap_pt", job.settings.poster_overlap},
            {"binding", job.settings.right_binding ? "right" : "left"},
            {"signature_pages", int(job.settings.signature_pages)}, {"creep_pt", job.settings.creep},
            {"percent", job.settings.percent}, {"auto_rotate", job.settings.auto_rotate},
            {"grayscale", job.grayscale}, {"rows", int(job.settings.rows)},
            {"columns", int(job.settings.columns)}, {"gap_x_pt", job.settings.gap_x},
            {"gap_y_pt", job.settings.gap_y}, {"margin_pt", job.settings.margin},
            {"offset_x_pt", job.settings.offset_x}, {"offset_y_pt", job.settings.offset_y},
            {"bleed_pt", job.settings.bleed}, {"trim_marks", job.settings.trim_marks},
            {"mark_offset_pt", job.settings.mark_offset}, {"mark_length_pt", job.settings.mark_length},
            {"mark_width_pt", job.settings.mark_width}}},
        {"preview_page", job.preview_page},
        {"stale", job.reprint_of.isEmpty() && (job.session != editor.session.document_session_generation() ||
            job.revision != editor.session.document().mutation_revision())},
        {"exact_reprint_available", job.directory && !job.artifact_sha256.isEmpty() &&
            (job.state == "saved" || job.state == "submitted")}};
  }
  void export_report(const QJsonObject& p) {
    if (!current || required(p, "job") != current->id)
      throw std::runtime_error("Choose the current captured job to export its report");
    const std::filesystem::path path(required(p, "path").toStdString());
    if (!path.is_absolute() || path.extension() != ".json" || std::filesystem::exists(path))
      throw std::runtime_error("Choose a new absolute .json report filename");
    QJsonObject report{{"schema", "vecto.print-job-report"}, {"version", 1},
        {"exported_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"job", job_json()}, {"qualification", "Unqualified physical output; ordinary RGB PDF, not certified PDF/X"},
        {"source_evidence", "Captured document and pinned-resource digests are recorded in job.provenance; see its explicit scope and completeness"}};
    const auto bytes = QJsonDocument(report).toJson(QJsonDocument::Indented);
    application::OutputPublication publication(path, static_cast<std::uint64_t>(bytes.size()));
    std::ofstream stream(publication.file(), std::ios::binary);
    stream.write(bytes.constData(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    if (!stream) throw std::runtime_error("Cannot write print job report");
    publication.commit({});
  }
  void reprint(const QJsonObject& p) {
    if (!current || required(p, "job") != current->id ||
        !job_json().value("exact_reprint_available").toBool())
      throw std::runtime_error("No retained successful job is available for exact reprint");
    if (!flag(p, "accept_warnings", false))
      throw std::runtime_error("Explicitly accept the original findings and an additional identical output");
    auto original = current;
    auto previous_report = job_json();
    previous_report.insert("exact_reprint_available", false);
    auto job = std::make_shared<Job>(*original);
    job->reprint_of = original->id;
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->state = "ready";
    job->accepted = false;
    job->os_job.clear();
    job->diagnostic.clear();
    job->destination.clear();
    current = job;
    auto request = p;
    request.insert("job", job->id);
    try { submit(request); }
    catch (...) {
      current = original;
      throw;
    }
    history.append(previous_report);
    while (history.size() > 8) history.removeFirst();
  }
  QJsonObject describe() const {
    QJsonArray printers, media, boards;
    if (!(busy && operation == "refresh")) {
      for (const auto& device : devices.devices) {
        QJsonArray sizes;
        for (const auto& m : device.media) sizes.append(media_json(m));
        QJsonArray stock;
        for (const auto& entry : device.stock) {
          auto record = media_json(entry.media);
          record.insert("source", entry.source);
          record.insert("type", entry.type);
          record.insert("weight_gsm", entry.weight_gsm);
          record.insert("evidence", entry.ready ? "device-reported-ready" : "supported-loaded-stock-unknown");
          stock.append(record);
        }
        printers.append(QJsonObject{{"name", device.name}, {"default", device.is_default},
            {"default_media", device.default_media}, {"media", sizes}, {"diagnostic", device.diagnostic},
            {"accepting_jobs", device.accepts_jobs}, {"color", device.color}, {"grayscale", device.grayscale},
            {"observed_at", device.observed_at}, {"evidence", "CUPS supported media; loaded stock unknown"},
            {"sides", QJsonArray::fromStringList(device.sides)}, {"stock", stock}});
      }
    }
    for (const auto& m : pdf_media()) media.append(media_json(m));
    for (const auto& board : editor.session.document().artboards()) {
      boards.append(QJsonObject{{"id", text(board.id.text())}, {"name", text(board.name)},
          {"width_pt", board.width * .75}, {"height_pt", board.height * .75},
          {"selected", board.batch_selected}, {"visible", board.visibility != core::Visibility::off}});
    }
    return {{"busy", busy}, {"printers", printers}, {"pdf_media", media}, {"artboards", boards},
        {"custom_pdf_media", QJsonObject{{"id", "custom"}, {"minimum_edge_mm", 10}, {"maximum_edge_mm", 5000}}},
        {"last_validated_settings", validated_settings},
        {"frame", double(editor.timeline.current_frame())}, {"job", job_json()}, {"history", history},
        {"presets", presets}, {"presets_diagnostic", presets_error}, {"preset_result", preset_result},
        {"diagnostic", busy && operation == "refresh" ? "Querying configured CUPS printers…" : devices.diagnostic},
        {"scope", "Everyday RGB composite with grid layouts and explicit front/back pairing. Physical output unqualified."}};
  }
  void prepare(const QJsonObject& p) {
    if (busy) throw std::runtime_error("Wait for the current print operation or cancel it");
    auto job = std::make_shared<Job>();
    job->parameters = p;
    job->settings = read_print_settings(p);
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto destination = required(p, "destination");
    if (destination != "printer" && destination != "pdf") throw std::runtime_error("Destination must be printer or pdf");
    job->printer = destination == "printer";
    job->grayscale = flag(p, "grayscale", false);
    const auto sides = text(std::string(application::print_sides_name(job->settings.sides)));
    auto media = pdf_media();
    if (job->printer) {
      const auto name = required(p, "printer");
      const auto device = std::find_if(devices.devices.begin(), devices.devices.end(),
          [&](const auto& d) { return d.name == name; });
      if (device == devices.devices.end()) throw std::runtime_error("Refresh and choose an available configured printer");
      if (!device->accepts_jobs || !device->diagnostic.isEmpty()) throw std::runtime_error(device->diagnostic.toStdString());
      if (job->grayscale ? !device->grayscale : !device->color)
        throw std::runtime_error("The printer does not report support for this color mode");
      if (!device->sides.contains(sides))
        throw std::runtime_error("The printer does not report support for this sides mode");
      job->device = *device;
      media = device->media;
    } else if (job->grayscale) throw std::runtime_error("Grayscale is currently a printer-managed option; PDF retains RGB color");
    const auto media_id = required(p, "media").toStdString();
    if (media_id == "custom" && !job->printer) {
      const double width = numeric(p, "paper_width_mm", 210);
      const double height = numeric(p, "paper_height_mm", 297);
      if (width < 10 || height < 10 || width > 5000 || height > 5000)
        throw std::runtime_error("Custom paper edges must be between 10 and 5000 mm");
      media.push_back({"custom", width * 72.0 / 25.4, height * 72.0 / 25.4});
    }
    const auto selected = std::find_if(media.begin(), media.end(), [&](const auto& m) { return m.id == media_id; });
    if (selected == media.end()) throw std::runtime_error("Choose supported paper; capabilities may have changed");
    job->settings.media = *selected;
    const auto source = p.contains("media_source") ? required(p, "media_source") : QStringLiteral("auto");
    const auto type = p.contains("media_type") ? required(p, "media_type") : QStringLiteral("auto");
    job->settings.media_source = source.toStdString();
    job->settings.media_type = type.toStdString();
    if (job->printer) {
      job->settings.media = resolve_print_media(job->device, text(media_id), source, type);
      job->findings.append(QJsonObject{{"severity", "notice"}, {"message",
          "Tray and stock choices come from device capabilities, not a physical stock inspection. Check loaded paper before printing."}});
    } else if (source != "auto" || type != "auto") {
      throw std::runtime_error("PDF paper does not select a printer tray or stock type");
    }
    if (job->settings.booklet) {
      job->findings.append(QJsonObject{{"severity", "notice"}, {"message",
          "Saddle-stitch booklets use two upright pages per side. Each signature is folded independently; added blank pages and inward creep are shown in the sheet mapping."}});
    }
    const auto ids = p.value("artboards");
    if (!ids.isArray() || ids.toArray().isEmpty() || ids.toArray().size() > 200)
      throw std::runtime_error("Choose an explicit ordered list of 1–200 artboards");
    if (p.contains("quantities") && !p.value("quantities").isObject())
      throw std::runtime_error("Quantities must map selected artboard IDs to whole numbers");
    const auto quantities = p.value("quantities").toObject();
    for (auto it = quantities.begin(); it != quantities.end(); ++it) {
      if (!ids.toArray().contains(it.key()) || !it.value().isDouble() || it.value().toDouble() < 1 ||
          it.value().toDouble() > 999 || it.value().toDouble() != std::floor(it.value().toDouble()))
        throw std::runtime_error("Each quantity must be 1–999 for a selected artboard");
    }
    application::OutputQueueBudget budget;
    std::map<std::string, std::shared_ptr<const application::OutputSnapshot>> captured;
    std::map<std::string, std::shared_ptr<const application::OutputSnapshot>> reusable;
    const double frame = p.contains("frame") ? numeric(p, "frame", 0)
        : static_cast<double>(editor.timeline.current_frame());
    if (frame != std::floor(frame) || std::abs(frame) > 1000000)
      throw std::runtime_error("Invalid captured frame");
    if (current && current->session == editor.session.document_session_generation() &&
        current->revision == editor.session.document().mutation_revision() &&
        current->frame == static_cast<std::int64_t>(frame) && current->settings.bleed == job->settings.bleed) {
      // Layout-only edits share the previous immutable captures and source
      // rasters. Keep only selected sources below, within the existing budget.
      for (std::size_t i = 0; i < current->files.size(); ++i)
        if (!current->sheets[i].blank)
          reusable.emplace(current->sheets[i].source.artboard, current->files[i].sequence_source);
    }
    std::vector<application::PrintPage> pages;
    for (const auto& id : ids.toArray()) {
      if (!id.isString()) throw std::runtime_error("Artboard IDs must be strings");
      const auto& boards = editor.session.document().artboards();
      const auto board = std::find_if(boards.begin(), boards.end(), [&](const auto& b) { return text(b.id.text()) == id.toString(); });
      if (board == boards.end()) throw std::runtime_error("A selected artboard no longer exists");
      if (board->visibility == core::Visibility::off) throw std::runtime_error("A selected artboard is hidden; choose visible artboards");
      const auto key = board->id.text();
      const int quantity = quantities.value(id.toString()).toInt(1);
      if (pages.size() + static_cast<unsigned>(quantity) > 2000)
        throw std::runtime_error("A print layout supports at most 2000 items; reduce quantities");
      auto existing = captured.find(key);
      if (existing == captured.end()) {
        const auto previous = reusable.find(key);
        if (previous != reusable.end()) {
          budget.add(*previous->second);
          existing = captured.emplace(key, previous->second).first;
          job->revision = previous->second->source_revision;
          job->frame = previous->second->frame;
          const auto raster = current->preview_sources.find(key);
          if (raster != current->preview_sources.end()) job->preview_sources.emplace(key, raster->second);
        }
      }
      if (existing == captured.end()) {
        core::RasterExportPreset preset;
        preset.format = core::OutputFormat::pdf;
        preset.scale = 1;
        auto capture = application::capture_output(editor, board->id, preset);
        capture.frame = static_cast<std::int64_t>(frame);
        // Bleed belongs to this immutable print capture, never source artwork.
        auto captured_board = *capture.document.find_artboard(board->id);
        const double bleed = job->settings.bleed / .75;
        captured_board.settings.bleed = {bleed, bleed, bleed, bleed};
        if (!capture.document.replace_artboard(std::move(captured_board))) throw std::runtime_error("Cannot capture print bleed");
        capture.size = application::output_size(board->width + 2 * bleed, board->height + 2 * bleed, capture.size.scale);
        budget.add(capture);
        job->revision = capture.source_revision;
        job->frame = capture.frame;
        existing = captured.emplace(key, std::make_shared<const application::OutputSnapshot>(std::move(capture))).first;
      }
      for (int repeat = 0; repeat < quantity; ++repeat) {
        pages.push_back({key, board->width * .75, board->height * .75});
        application::OutputBatchFile file;
        file.snapshot.frame = job->frame;
        file.sequence_source = existing->second;
        job->files.push_back(std::move(file));
      }
    }
    job->session = editor.session.document_session_generation();
    job->sheets = application::plan_print(pages, job->settings);
    if (job->settings.booklet || job->settings.paired_cards || job->settings.poster) {
      auto sources = std::move(job->files);
      job->files.reserve(job->sheets.size());
      for (const auto& placement : job->sheets) job->files.push_back(sources.at(placement.source_index));
    }
    if (!job->printer && job->side_count() * job->settings.copies > 10000)
      throw std::runtime_error("PDF output is limited to 10000 sheets including copies");
    for (const auto& sheet : job->sheets)
      if (sheet.clipped) job->findings.append(QJsonObject{{"severity", "warning"}, {"message",
          "Artwork extends outside the printable area and will be clipped. Use Shrink or Fit, or choose larger paper to preserve it."}});
    job->directory = std::make_shared<QTemporaryDir>();
    if (!job->directory->isValid()) throw std::runtime_error("Cannot create private print staging directory");
    job->pdf = job->directory->filePath("print.pdf");
    const double requested_page = numeric(p, "preview_page", 0);
    if (requested_page < 0 || requested_page > 1999 || requested_page != std::floor(requested_page))
      throw std::runtime_error("Preview page must be a whole number from 0 to 1999");
    const int page = std::min(static_cast<int>(requested_page), static_cast<int>(job->side_count()) - 1);
    if (current) {
      auto previous_report = job_json();
      previous_report.insert("exact_reprint_available", false);
      history.append(previous_report);
      while (history.size() > 8) history.removeFirst();
    }
    current = job;
    stage(job, page);
  }
  void prepare_test(const QJsonObject& p) {
    if (!current || required(p, "job") != current->id || current->state != "ready" ||
        current->files.size() != current->sheets.size())
      throw std::runtime_error("Prepare a complete job before selecting a test sheet");
    if (job_json().value("stale").toBool()) throw std::runtime_error("Artwork changed; prepare a fresh test preview");
    const auto page = numeric(p, "page", 0);
    if (page < 0 || page != std::floor(page) || page >= current->side_count())
      throw std::runtime_error("Choose a resolved side from the captured job");
    const unsigned stride = current->settings.sides == application::PrintSides::one_sided ? 1 : 2;
    const auto first = application::print_side_index(static_cast<unsigned>(page) / stride * stride,
        current->sheets.back().sheet_index + 1, 1, true, current->settings.reverse_order, current->settings.sides);
    if (!first) throw std::runtime_error("The selected physical sheet has no captured front");
    auto job = std::make_shared<Job>(*current);
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->test_of = current->id;
    job->test_sheet = static_cast<unsigned>(page) / stride + 1;
    job->state = "rendering";
    job->settings.copies = 1;
    job->settings.collate = true;
    job->settings.reverse_order = false;
    job->parameters.insert("copies", 1);
    job->parameters.insert("collate", true);
    job->parameters.insert("reverse_order", false);
    job->sheets.clear();
    job->files.clear();
    for (std::size_t i = 0; i < current->sheets.size(); ++i) {
      const auto& placement = current->sheets[i];
      if (placement.sheet_index < *first || placement.sheet_index >= *first + stride) continue;
      job->sheets.push_back(placement);
      job->sheets.back().sheet_index -= *first;
      job->files.push_back(current->files[i]);
    }
    job->artifact_sha256.clear();
    job->artifact_bytes = 0;
    job->directory = std::make_shared<QTemporaryDir>();
    if (!job->directory->isValid()) throw std::runtime_error("Cannot stage the captured test sheet");
    job->pdf = job->directory->filePath("test.pdf");
    job->findings.append(QJsonObject{{"severity", "notice"}, {"message",
        QStringLiteral("Test output: one copy of resolved physical sheet %1, including its paired back when two-sided. Original placement and booklet creep are unchanged.").arg(job->test_sheet)}});
    auto previous_report = job_json();
    previous_report.insert("exact_reprint_available", false);
    history.append(previous_report);
    while (history.size() > 8) history.removeFirst();
    current = job;
    stage(job, 0);
  }
  void stage(const std::shared_ptr<Job>& job, int page) {
    // A new capture must not inherit the previous job's retention deadline.
    retained.invalidate();
    start("preparing", [this, job, page](std::stop_token stop) {
      compose_preview(job, page, stop);
      if (stop.stop_requested()) throw std::runtime_error("Preparation superseded");
      if (job->settings.poster) {
        application::prepare_print_labels(job->sheets, stop);
        compose_preview(job, page, stop);
      }
      std::vector<application::OutputBatchFile*> files;
      for (auto& file : job->files) files.push_back(&file);
      application::PdfJobResult result;
      {
        renderer::OutputRenderer output;
        result = application::export_pdf(output, files, job->pdf.toStdString(), stop,
            [this](std::size_t page) { progress = static_cast<unsigned>(page); }, job->sheets,
            job->printer ? 1 : job->settings.copies,
            job->settings.collate, job->settings.reverse_order,
            job->settings.sides != application::PrintSides::one_sided);
      }
      const auto add_finding = [&](const QJsonObject& finding) {
        if (!job->findings.contains(finding)) job->findings.append(finding);
      };
      for (const auto& finding : result.findings)
        add_finding(QJsonObject{{"severity", finding.severity == application::PdfFinding::Severity::warning ? "warning" : "notice"},
            {"message", text(finding.message)}, {"page", text(finding.page)}});
      add_finding(QJsonObject{{"severity", "notice"}, {"message",
          job->printer ? "Printer manages composite color. Driver scaling and physical output are unqualified; use an actual-size test before precision work."
                       : "Ordinary RGB PDF; not certified PDF/X or a production ink proof. Text is outlined."}});
      if (!job->printer && job->settings.sides != application::PrintSides::one_sided)
        add_finding(QJsonObject{{"severity", "notice"}, {"message",
            "PDF pages are paired front/back, including blank backs. Select the matching long-edge or short-edge duplex mode in the receiving print dialog; PDF does not operate the printer."}});
      job->artifact_sha256 = artifact_digest(job->pdf, stop);
      job->artifact_bytes = QFileInfo(job->pdf).size();
      job->provenance = print_provenance(job->files, stop);
      job->state = "ready";
    });
  }
  void render_preview(int page) {
    if (!current || current->state != "ready" || page < 0 ||
        static_cast<unsigned>(page) >= current->side_count())
      throw std::runtime_error("Choose an available captured sheet");
    auto job = current;
    start("preview", [this, job, page](std::stop_token stop) {
      compose_preview(job, page, stop);
      job->state = "ready";
    });
  }
  void compose_preview(const std::shared_ptr<Job>& job, int page, std::stop_token stop) {
    const auto source_sheet = application::print_side_index(static_cast<unsigned>(page),
        job->sheets.back().sheet_index + 1, 1, true, job->settings.reverse_order, job->settings.sides);
    const auto& media = job->sheets.front().media;
    const double preview_scale = std::min(900.0 / media.width, 900.0 / media.height);
    QImage composed(static_cast<int>(std::ceil(media.width * preview_scale)),
        static_cast<int>(std::ceil(media.height * preview_scale)), QImage::Format_ARGB32_Premultiplied);
    composed.fill(Qt::white);
    QPainter painter(&composed);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(preview_scale, preview_scale);
    for (std::size_t i = 0; i < job->sheets.size(); ++i) {
      const auto& placement = job->sheets[i];
      if (!source_sheet || placement.sheet_index != *source_sheet || placement.blank) continue;
      if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
      auto found = job->preview_sources.find(placement.source.artboard);
      if (found == job->preview_sources.end()) {
        auto capture = *job->files[i].sequence_source;
        const double w = (placement.source.width + 2 * placement.bleed) / .75;
        const double h = (placement.source.height + 2 * placement.bleed) / .75;
        const double scale = std::min(600.0 / w, 600.0 / h);
        capture.preset.format = core::OutputFormat::png;
        capture.preset.scale = scale;
        capture.size = application::output_size(w, h, scale);
        auto result = renderer::render_output_preview(capture, stop);
        auto image = QImage::fromData(result.png.data(), static_cast<int>(result.png.size()), "PNG");
        if (image.isNull()) throw std::runtime_error("Cannot decode captured print preview");
        found = job->preview_sources.emplace(placement.source.artboard, std::move(image)).first;
      }
      painter.save();
      const auto& cell = placement.cell;
      painter.setClipRect(QRectF(cell.x, cell.y, cell.width, cell.height));
      painter.save();
      if (placement.tile_rows) {
        const auto& window = placement.tile_window;
        painter.setClipRect(QRectF(window.x, window.y, window.width, window.height), Qt::IntersectClip);
      }
      const auto& t = placement.page_to_sheet;
      painter.setTransform(QTransform(t.a, t.b, t.c, t.d, t.tx, t.ty), true);
      painter.setClipRect(QRectF(-placement.bleed, -placement.bleed,
          placement.source.width + 2 * placement.bleed, placement.source.height + 2 * placement.bleed), Qt::IntersectClip);
      painter.drawImage(QRectF(placement.content_offset_x - placement.bleed, -placement.bleed,
          placement.source.width + 2 * placement.bleed, placement.source.height + 2 * placement.bleed), found->second);
      painter.restore();
      painter.setPen(QPen(Qt::black, placement.mark_width));
      for (const auto& mark : application::print_trim_marks(placement))
        painter.drawLine(QPointF(mark.from.x, mark.from.y), QPointF(mark.to.x, mark.to.y));
      if (placement.label_path) {
        painter.save();
        painter.translate(placement.label_origin.x - placement.label_path->bounds.x,
                          placement.label_origin.y - placement.label_path->bounds.y);
        painter.fillPath(annotation_path(*placement.label_path), Qt::black);
        painter.restore();
      }
      painter.restore();
    }
    painter.end();
    job->preview = std::move(composed);
    job->preview_page = page;
    auto frame = std::make_shared<PrintPreview>();
    frame->job = job->id;
    frame->page = page;
    frame->pages = static_cast<int>(job->side_count());
    frame->media = media_json(media);
    frame->image = job->preview;
    if (!stop.stop_requested()) published_preview.store(std::move(frame));
  }
  void submit(const QJsonObject& p) {
    if (!current || required(p, "job") != current->id || current->state != "ready")
      throw std::runtime_error("Prepare a new job before submission; submitted jobs are never retried automatically");
    if (!flag(p, "accept_warnings", false)) throw std::runtime_error("Review and explicitly accept this captured job's findings");
    if (current->reprint_of.isEmpty() && (current->session != editor.session.document_session_generation() ||
        current->revision != editor.session.document().mutation_revision()))
      throw std::runtime_error("The document changed. Prepare a fresh preview before output");
    auto job = current;
    job->accepted = true;
    if (!job->printer) {
      job->destination = required(p, "path");
      const std::filesystem::path path(job->destination.toStdString());
      if (!path.is_absolute() || path.extension() != ".pdf") throw std::runtime_error("Choose an absolute .pdf destination");
      if (std::filesystem::exists(path)) throw std::runtime_error("Output exists; choose a new filename");
    }
    start("submit", [job](std::stop_token stop) {
      if (artifact_digest(job->pdf, stop) != job->artifact_sha256)
        throw std::runtime_error("Retained print artifact changed; output refused");
      if (job->printer) {
        const auto fresh = describe_print_device(job->device.name, stop);
        if (!fresh.accepts_jobs || (job->grayscale ? !fresh.grayscale : !fresh.color) ||
            !fresh.sides.contains(text(std::string(application::print_sides_name(job->settings.sides)))) ||
            resolve_print_media(fresh, text(job->settings.media.id), text(job->settings.media_source),
                                text(job->settings.media_type)) != job->settings.media)
          throw std::runtime_error("Printer capabilities changed; prepare the job again");
        job->os_job = submit_print_device(fresh, job->settings, job->grayscale, job->pdf, stop);
        job->state = "submitted";
        job->diagnostic = "Accepted by CUPS; physical completion is not confirmed";
      } else {
        const auto bytes = std::filesystem::file_size(job->pdf.toStdString());
        application::OutputPublication publication(job->destination.toStdString(), bytes);
        std::filesystem::copy_file(job->pdf.toStdString(), publication.file());
        publication.commit(stop);
        job->state = "saved";
      }
      job->files.clear();
    });
  }
};

PrintController::PrintController(core::EditorServices& editor, QWidget& owner)
    : QObject(&owner), impl_(std::make_unique<Impl>(editor)) {
  setObjectName("VectoPrintController");
  impl_->timer.setInterval(50);
  connect(&impl_->timer, &QTimer::timeout, this, [this] { impl_->poll(); });
  impl_->timer.start();
}
PrintController::~PrintController() = default;
QJsonObject PrintController::request(const QString& operation, const QJsonObject& parameters) {
  auto& s = *impl_;
  s.poll();
  if (operation == "describe") return s.describe();
  if (operation == "cancel" && s.busy) {
    if (s.operation != "refresh" && (!s.current || required(parameters, "job") != s.current->id))
      throw std::runtime_error("Name the active captured job to cancel it");
    s.superseded = false;
    s.worker.request_stop();
    return {{"status", "cancelling"}};
  }
  if (s.busy) throw std::runtime_error("Print work is active; wait or cancel it first");
  if (operation == "refresh") s.start("refresh", [&s](std::stop_token stop) { s.devices = discover_print_devices(stop); });
  else if (operation == "prepare") s.prepare(parameters);
  else if (operation == "prepare_preset") s.prepare_preset(parameters);
  else if (operation == "preset") s.preset(parameters);
  else if (operation == "prepare_test") s.prepare_test(parameters);
  else if (operation == "preview") {
    const auto page = numeric(parameters, "page", 0);
    if (page < 0 || page > 1999 || page != std::floor(page))
      throw std::runtime_error("Preview page must be a whole number from 0 to 1999");
    s.render_preview(static_cast<int>(page));
  }
  else if (operation == "submit") s.submit(parameters);
  else if (operation == "report") s.export_report(parameters);
  else if (operation == "reprint") s.reprint(parameters);
  else if (operation == "cancel" || operation == "status") {
    if (!s.current || required(parameters, "job") != s.current->id) throw std::runtime_error("Unknown print job");
    auto job = s.current;
    if (operation == "cancel" && job->os_job.isEmpty()) {
      if (job->state != "ready") throw std::runtime_error("This job has no pending work to cancel");
      job->files.clear();
      job->directory.reset();
      job->state = "cancelled";
    } else if (!job->os_job.isEmpty()) {
      s.start(operation, [job, operation](std::stop_token stop) {
        if (operation == "cancel") {
          cancel_print_device(job->os_job, stop);
          job->state = "cancel_requested";
          job->diagnostic = "CUPS cancellation requested; sheets already printed cannot be recalled";
        } else job->diagnostic = print_device_status(job->os_job, stop);
      });
    }
  } else throw std::runtime_error("Unknown print operation");
  return s.describe();
}
QImage PrintController::preview() const {
  return !impl_->busy && impl_->current ? impl_->current->preview : QImage{};
}
std::shared_ptr<const PrintPreview> PrintController::preview_frame() const {
  return impl_->published_preview.load();
}
void PrintController::supersede_preparation() {
  if (impl_->busy && (impl_->operation == "preparing" || impl_->operation == "preview")) {
    impl_->superseded = true;
    impl_->worker.request_stop();
  }
}
QJsonObject PrintController::window_draft() const {
  return impl_->window_session == impl_->editor.session.document_session_generation()
      ? impl_->window_settings : QJsonObject{};
}
void PrintController::set_window_draft(QJsonObject settings) {
  impl_->window_settings = std::move(settings);
  impl_->window_session = impl_->editor.session.document_session_generation();
}
PrintController& print_controller(core::EditorServices& editor, QWidget& owner) {
  for (auto* child : owner.children())
    if (auto* service = dynamic_cast<PrintController*>(child)) return *service;
  return *new PrintController(editor, owner);
}
}  // namespace vecto_desktop
