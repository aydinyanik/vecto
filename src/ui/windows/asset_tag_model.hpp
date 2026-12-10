#pragma once

#include "vecto/application/image_tagger.hpp"
#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtGui/QImage>
#include <array>
#include <stop_token>

namespace vecto::ui::windows {
struct AssetTagModel final {
  application::ImageTaggerSpec spec;
  QString name;
  QString key;
  std::array<float, 3> mean{}, deviation{};
  bool bicubic{};
};
QByteArray tag_file_hash(const QString&, std::stop_token = {});
AssetTagModel read_asset_tag_model(const QString& directory, const QString& runtime, std::stop_token = {});
std::vector<float> prepare_tag_pixels(const QImage&, const AssetTagModel&);
QImage tag_source_image(const QImage&);
void write_builtin_tag_metadata(const QString& directory);
QString default_tag_storage();
QString tag_runtime_library(const QString& storage);
}  // namespace vecto::ui::windows
