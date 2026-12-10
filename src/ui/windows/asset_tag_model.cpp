#include "asset_tag_model.hpp"
#include "vecto/core/half_float.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QStandardPaths>
#include <QtCore/QtEndian>
#include <QtGui/QPainter>
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

static void initialize_tag_resources() { Q_INIT_RESOURCE(vecto_asset_tags); }

namespace vecto::ui::windows {
namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
QByteArray read(const QString& path, qint64 limit) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly) && file.size() > 0 && file.size() <= limit, "Missing or oversized model package file");
  const auto bytes = file.readAll();
  require(bytes.size() == file.size(), "Cannot read model package file");
  return bytes;
}
QString local(const QString& root, const QString& name) {
  require(!name.isEmpty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\\') && !name.contains(':'),
      "Model package filenames must be local basenames");
  return QDir(root).filePath(name);
}
std::filesystem::path path(const QString& value) { return std::filesystem::path(value.toStdU16String()); }
struct Weight { int pixel; float value; };
using Weights = std::vector<std::vector<Weight>>;
Weights weights(int from, int to, bool cubic) {
  Weights result(static_cast<std::size_t>(to));
  const auto scale = static_cast<double>(from) / to;
  const auto filter_scale = std::max(1.0, scale);
  const auto support = (cubic ? 2.0 : 1.0) * filter_scale;
  for (int target = 0; target < to; ++target) {
    const auto center = (target + 0.5) * scale;
    const auto first = std::max(0, static_cast<int>(std::floor(center - support + 0.5)));
    const auto last = std::min(from, static_cast<int>(std::floor(center + support + 0.5)));
    auto& row = result[static_cast<std::size_t>(target)];
    double total{};
    for (int source = first; source < last; ++source) {
      const auto x = std::abs((source + 0.5 - center) / filter_scale);
      const auto value = !cubic ? std::max(0.0, 1.0 - x) : x < 1 ? (1.5 * x - 2.5) * x * x + 1 :
          x < 2 ? ((-0.5 * x + 2.5) * x - 4) * x + 2 : 0;
      row.push_back({source, static_cast<float>(value)}); total += value;
    }
    for (auto& weight : row) weight.value /= static_cast<float>(total);
  }
  return result;
}
}  // namespace

QByteArray tag_file_hash(const QString& path, std::stop_token stop) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly) && file.size() <= 1152LL * 1024 * 1024, "Cannot read or hash this asset/model file");
  QCryptographicHash hash(QCryptographicHash::Sha256);
  while (!file.atEnd()) {
    if (stop.stop_requested()) throw std::runtime_error("AI tagging cancelled");
    const auto bytes = file.read(64 * 1024);
    require(!bytes.isEmpty(), "Cannot read asset/model data");
    hash.addData(bytes);
  }
  return hash.result().toHex();
}

AssetTagModel read_asset_tag_model(const QString& directory, const QString& runtime, std::stop_token stop) {
  AssetTagModel result;
  const auto metadata = read(QDir(directory).filePath("model.json"), 64 * 1024);
  QJsonParseError error;
  const auto doc = QJsonDocument::fromJson(metadata, &error);
  require(error.error == QJsonParseError::NoError && doc.isObject(), "Invalid model.json");
  const auto config = doc.object();
  require(config.value("format").toString() == "vecto-image-tags-1", "Unsupported model package format");
  result.name = config.value("name").toString();
  require(!result.name.trimmed().isEmpty() && result.name.toUtf8().size() <= 512 &&
      std::ranges::none_of(result.name, [](QChar c) { return c.category() == QChar::Other_Control; }), "Give the model a short printable name");
  auto& spec = result.spec;
  spec.runtime = path(runtime);
  const auto model_path = local(directory, config.value("model").toString());
  spec.model = path(model_path);
  spec.input = config.value("input").toString().toStdString();
  spec.output = config.value("output").toString().toStdString();
  spec.side = config.value("size").toInt();
  spec.dimension = config.value("dimension").toInt();
  require(!spec.input.empty() && !spec.output.empty() && spec.side >= 32 && spec.side <= 1024 &&
      spec.dimension >= 1 && spec.dimension <= 16384, "Invalid model input/output settings");
  const auto interpolation = config.value("interpolation").toString();
  require(interpolation == "bilinear" || interpolation == "bicubic", "Use bilinear or bicubic interpolation");
  result.bicubic = interpolation == "bicubic";
  const auto mean = config.value("mean").toArray(), deviation = config.value("std").toArray();
  require(mean.size() == 3 && deviation.size() == 3, "RGB mean and std require three values");
  for (int i = 0; i < 3; ++i) {
    const auto m = mean[i].toDouble(999), s = deviation[i].toDouble(-1);
    require(std::isfinite(m) && std::abs(m) <= 16 && std::isfinite(s) && s > 0.000001 && s <= 16, "Invalid RGB normalization");
    result.mean[static_cast<std::size_t>(i)] = static_cast<float>(m);
    result.deviation[static_cast<std::size_t>(i)] = static_cast<float>(s);
  }
  const auto labels_bytes = read(local(directory, config.value("labels").toString()), 1024 * 1024);
  const auto labels_doc = QJsonDocument::fromJson(labels_bytes, &error);
  require(error.error == QJsonParseError::NoError && labels_doc.isArray(), "Labels must be a JSON array of strings");
  const auto labels = labels_doc.array();
  require(!labels.isEmpty() && labels.size() <= 8192, "Use 1–8192 candidate labels");
  QSet<QString> seen;
  for (const auto& item : labels) {
    const auto label = item.toString();
    require(!label.trimmed().isEmpty() && label.toUtf8().size() <= 128 && !seen.contains(label) &&
        std::ranges::none_of(label, [](QChar c) { return c.category() == QChar::Other_Control; }), "Invalid or duplicate model label");
    seen.insert(label); spec.labels.push_back(label.toStdString());
  }
  const auto scale = config.value("logit_scale"), bias = config.value("logit_bias");
  require(scale.isUndefined() == bias.isUndefined(), "Set logit_scale and logit_bias together");
  if (!scale.isUndefined()) {
    const auto s = scale.toDouble(-1), b = bias.toDouble(1e9);
    require(std::isfinite(s) && s > 0 && s <= 1000 && std::isfinite(b) && std::abs(b) <= 1000, "Invalid logit_scale/logit_bias calibration");
    spec.calibrated = true; spec.logit_scale = static_cast<float>(s); spec.logit_bias = static_cast<float>(b);
  }
  if (const auto threshold = config.value("threshold"); !threshold.isUndefined()) {
    const auto t = threshold.toDouble(std::nan(""));
    require(std::isfinite(t) && (!spec.calibrated || (t >= 0 && t <= 1)), "Invalid suggestion threshold");
    spec.threshold = static_cast<float>(t);
  }
  if (const auto tags = config.value("max_tags"); !tags.isUndefined()) {
    spec.max_tags = tags.toInt(0);
    require(spec.max_tags >= 1 && spec.max_tags <= 10, "max_tags must be 1–10");
  }
  if (const auto gap = config.value("max_logit_gap"); !gap.isUndefined()) {
    const auto value = gap.toDouble(-1);
    require(spec.calibrated && std::isfinite(value) && value >= 0 && value <= 100, "max_logit_gap needs calibration and a value from 0 to 100");
    spec.max_logit_gap = static_cast<float>(value);
  }
  if (const auto similarity = config.value("max_tag_similarity"); !similarity.isUndefined()) {
    const auto value = similarity.toDouble(std::nan(""));
    require(std::isfinite(value) && value >= -1 && value <= 1, "max_tag_similarity must be a cosine from -1 to 1");
    spec.max_tag_similarity = static_cast<float>(value);
  }
  const auto mode = config.value("mode").toString();
  require(mode == "embedding" || mode == "classifier", "Use embedding or classifier output mode");
  QByteArray embedding_bytes;
  if (mode == "embedding") {
    const auto format = config.value("embedding_format").toString("float32");
    require(format == "float32" || format == "float16", "Use float32 or float16 embedding_format");
    const qsizetype width = format == "float16" ? 2 : 4;
    embedding_bytes = read(local(directory, config.value("embeddings").toString()), 64 * 1024 * 1024);
    require(embedding_bytes.size() == static_cast<qsizetype>(spec.labels.size()) * spec.dimension * width, "Tag embedding dimensions do not match labels");
    const auto count = static_cast<std::size_t>(embedding_bytes.size() / width);
    spec.embeddings.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      const auto* data = embedding_bytes.constData() + i * static_cast<std::size_t>(width);
      const auto value = width == 2 ? core::half_to_float(qFromLittleEndian<quint16>(data)) : std::bit_cast<float>(qFromLittleEndian<quint32>(data));
      require(std::isfinite(value), "Invalid tag embedding value"); spec.embeddings.push_back(value);
    }
    for (std::size_t row = 0; row < spec.labels.size(); ++row) {
      double length{};
      for (int i = 0; i < spec.dimension; ++i) { const auto v = spec.embeddings[row * static_cast<std::size_t>(spec.dimension) + static_cast<std::size_t>(i)]; length += v * v; }
      require(std::abs(length - 1) < 0.02, "Text embeddings must be normalized to unit length");
    }
  } else require(static_cast<std::size_t>(spec.dimension) == spec.labels.size(), "Classifier output dimension must match its labels");
  const auto model_hash = tag_file_hash(model_path, stop);
  const auto expected = config.value("model_sha256").toString().toLatin1();
  require(expected.isEmpty() || expected == model_hash, "The model SHA-256 does not match model.json");
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(QByteArrayLiteral("Vecto white-contain512 RGB separable-resample-v1"));
  hash.addData(metadata); hash.addData(labels_bytes); hash.addData(embedding_bytes); hash.addData(model_hash);
  result.key = QString::fromLatin1(hash.result().toHex());
  return result;
}

QImage tag_source_image(const QImage& input) {
  require(!input.isNull(), "No usable preview for AI tagging");
  QImage image(512, 512, QImage::Format_RGB32);
  image.fill(Qt::white);
  const auto size = input.size().scaled(image.size(), Qt::KeepAspectRatio);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawImage(QRect(QPoint((512 - size.width()) / 2, (512 - size.height()) / 2), size), input);
  return image;
}

std::vector<float> prepare_tag_pixels(const QImage& input, const AssetTagModel& model) {
  const auto image = tag_source_image(input);
  const int side = model.spec.side;
  const auto filter = weights(512, side, model.bicubic);
  std::vector<float> horizontal(static_cast<std::size_t>(side) * 512 * 3);
  for (int y = 0; y < 512; ++y) for (int x = 0; x < side; ++x) for (int channel = 0; channel < 3; ++channel) {
    double sum{};
    for (const auto& weight : filter[static_cast<std::size_t>(x)]) {
      const auto color = image.pixel(weight.pixel, y);
      sum += weight.value * (channel == 0 ? qRed(color) : channel == 1 ? qGreen(color) : qBlue(color));
    }
    horizontal[(static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)) * 3 + static_cast<std::size_t>(channel)] =
        static_cast<float>(std::clamp(std::round(sum), 0.0, 255.0));
  }
  std::vector<float> result(static_cast<std::size_t>(side) * side * 3);
  for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) for (std::size_t channel = 0; channel < 3; ++channel) {
    double sum{};
    for (const auto& weight : filter[static_cast<std::size_t>(y)])
      sum += weight.value * horizontal[(static_cast<std::size_t>(weight.pixel) * side + static_cast<std::size_t>(x)) * 3 + channel];
    result[channel * static_cast<std::size_t>(side) * side + static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)] =
        (static_cast<float>(std::clamp(std::round(sum), 0.0, 255.0)) / 255 - model.mean[channel]) / model.deviation[channel];
  }
  return result;
}

void write_builtin_tag_metadata(const QString& directory) {
  initialize_tag_resources();
  require(QDir().mkpath(directory), "Cannot create the model folder");
  for (const auto* name : {"model.json", "tags.json", "tags.f16", "MODEL-LICENSE.txt", "README.md"}) {
    const auto bytes = read(QString(":/vecto/ai/") + name, 16 * 1024 * 1024);
    QSaveFile file(QDir(directory).filePath(name));
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(), "Cannot save model metadata");
  }
}
QString default_tag_storage() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/AssetTagging"; }
QString tag_runtime_library(const QString& storage) {
#ifdef _WIN32
  return storage + "/runtime-1.23.2/onnxruntime.dll";
#elif defined(__APPLE__)
  return storage + "/runtime-1.23.2/libonnxruntime.1.23.2.dylib";
#else
  return storage + "/runtime-1.23.2/libonnxruntime.so.1.23.2";
#endif
}
}  // namespace vecto::ui::windows
