#include "print_provenance.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/text_font_resources.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QSysInfo>
#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <ostream>
#include <set>
#include <stdexcept>
#include <streambuf>

namespace vecto_desktop {
namespace {
class DigestBuffer final : public std::streambuf {
 public:
  explicit DigestBuffer(std::stop_token stop) : stop_(stop) {
    setp(buffer_.data(), buffer_.data() + buffer_.size());
  }
  QString finish() {
    sync();
    return QString::fromLatin1(hash_.result().toHex());
  }
 protected:
  int sync() override {
    if (stop_.stop_requested()) throw std::runtime_error("Print provenance cancelled");
    hash_.addData(QByteArrayView(pbase(), pptr() - pbase()));
    setp(buffer_.data(), buffer_.data() + buffer_.size());
    return 0;
  }
  int_type overflow(int_type value) override {
    sync();
    if (!traits_type::eq_int_type(value, traits_type::eof())) {
      *pptr() = traits_type::to_char_type(value);
      pbump(1);
    }
    return traits_type::not_eof(value);
  }
 private:
  std::stop_token stop_;
  QCryptographicHash hash_{QCryptographicHash::Sha256};
  std::array<char, 65536> buffer_{};
};

QString digest(std::span<const std::uint8_t> bytes, std::stop_token stop) {
  DigestBuffer buffer(stop);
  std::ostream stream(&buffer);
  stream.exceptions(std::ios::badbit | std::ios::failbit);
  stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return buffer.finish();
}
QString document_digest(const vecto::core::Document& document, std::stop_token stop) {
  DigestBuffer buffer(stop);
  std::ostream stream(&buffer);
  stream.exceptions(std::ios::badbit | std::ios::failbit);
  vecto::core::DocumentCodec::encode(stream, document);
  return buffer.finish();
}
QJsonObject image_evidence(const vecto::core::ImagePixels& image, std::stop_token stop) {
  QJsonObject result{{"width", int(image.width)}, {"height", int(image.height)},
      {"encoding", "premultiplied linear-sRGB RGBA binary16, little-endian"},
      {"interpretation", QString::fromStdString(image.interpretation)},
      {"frame_begin", image.frame_begin}, {"frame_end", image.frame_end}};
  const bool complete = image.half_rgba.size() == std::uint64_t(image.width) * image.height &&
      image.width > 0 && image.height > 0 && !image.external;
  result.insert("complete", complete);
  if (!complete) {
    result.insert("diagnostic", "Full CPU pixels are unavailable; no device readback was performed");
    return result;
  }
  DigestBuffer buffer(stop);
  std::ostream stream(&buffer);
  stream.exceptions(std::ios::badbit | std::ios::failbit);
  if constexpr (std::endian::native == std::endian::little) {
    stream.write(reinterpret_cast<const char*>(image.half_rgba.data()),
        static_cast<std::streamsize>(image.half_rgba.size() * sizeof(vecto::core::HalfPixel)));
  } else {
    for (const auto& pixel : image.half_rgba) {
      for (const auto channel : pixel) {
        stream.put(static_cast<char>(channel & 255));
        stream.put(static_cast<char>(channel >> 8));
      }
    }
  }
  result.insert("sha256", buffer.finish());
  result.insert("bytes", QString::number(image.half_rgba.size() * 8));
  return result;
}
}

QJsonObject print_provenance(std::span<const vecto::application::OutputBatchFile> files, std::stop_token stop) {
  QJsonArray captures;
  std::set<std::string> artboards;
  std::map<const vecto::core::ImagePixels*, QJsonObject> images;
  std::map<const vecto::core::TextFontResource*, QString> fonts;
  bool complete = true;
  for (const auto& file : files) {
    const auto& snapshot = file.sequence_source ? *file.sequence_source : file.snapshot;
    const auto id = snapshot.artboard.text();
    if (!artboards.insert(id).second) continue;
    if (stop.stop_requested()) throw std::runtime_error("Print provenance cancelled");
    QJsonArray image_records, font_records, profile_records;
    std::map<std::string, std::shared_ptr<const vecto::core::ImagePixels>> ordered_images(
        snapshot.images.begin(), snapshot.images.end());
    for (const auto& [key, image] : ordered_images) {
      QJsonObject record{{"key", QString::fromStdString(key)}, {"complete", false}};
      if (image) {
        auto found = images.find(image.get());
        if (found == images.end()) found = images.emplace(image.get(), image_evidence(*image, stop)).first;
        record = found->second;
        record.insert("key", QString::fromStdString(key));
      }
      complete = complete && record.value("complete").toBool();
      image_records.append(record);
    }
    std::map<std::string, vecto::core::TextFontResources> ordered_fonts(snapshot.fonts.begin(), snapshot.fonts.end());
    for (const auto& [key, resources] : ordered_fonts) {
      QJsonArray blobs, aliases;
      for (const auto& font : resources.blobs) {
        if (!font || font->bytes.empty()) {
          complete = false;
          blobs.append(QJsonObject{{"complete", false}});
          continue;
        }
        auto found = fonts.find(font.get());
        if (found == fonts.end()) found = fonts.emplace(font.get(), digest(font->bytes, stop)).first;
        blobs.append(QJsonObject{{"sha256", found->second}, {"bytes", QString::number(font->bytes.size())},
            {"fingerprint", QString::number(font->fingerprint)}, {"complete", true}});
      }
      for (const auto& alias : resources.family_aliases) {
        aliases.append(QJsonObject{{"requested", QString::fromStdString(alias.requested)},
            {"resolved", QString::fromStdString(alias.resolved)}});
      }
      font_records.append(QJsonObject{{"key", QString::fromStdString(key)}, {"blobs", blobs}, {"aliases", aliases}});
    }
    const auto profile = [&](const char* role, const vecto::core::IccProfileRef& ref) {
      if (!ref) return;
      const bool available = !ref->bytes.empty();
      complete = complete && available;
      profile_records.append(QJsonObject{{"role", role}, {"declared_sha256", QString::fromStdString(ref->sha256)},
          {"sha256", available ? digest(ref->bytes, stop) : QString{}},
          {"bytes", QString::number(ref->bytes.size())}, {"complete", available}});
    };
    profile("document_cmyk", snapshot.document.color.cmyk_profile());
    const auto output = vecto::application::output_color_profile(snapshot);
    profile("artboard_output", output.icc);
    captures.append(QJsonObject{{"artboard", QString::fromStdString(id)},
        {"captured_document_sha256", document_digest(snapshot.document, stop)},
        {"images", image_records}, {"fonts", font_records}, {"icc_profiles", profile_records},
        {"output_profile_builtin", output.custom() ? QJsonValue{} : QJsonValue(int(output.built_in))}});
  }
  return {{"schema", "vecto.print-capture-provenance"}, {"version", 1},
      {"captures", captures}, {"listed_resource_digests_complete", complete},
      {"document_encoding", "Vecto DocumentCodec JSON with captured print overrides; not the unmodified source file"},
      {"scope", "Captured document, pinned CPU images/fonts and explicit ICC resources. Other media/FX resources, built-in profile bytes, external asset files, SDK/build identity and independent qualification are not certified by these digests."},
      {"runtime", QJsonObject{{"qt", QT_VERSION_STR}, {"platform", QSysInfo::productType()},
          {"abi", QSysInfo::buildAbi()}}}};
}
}
