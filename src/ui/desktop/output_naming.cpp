#include "output_naming.hpp"
#include <QtCore/QDir>
#include <QtCore/QString>
#include <exception>
#include <stdexcept>

namespace vecto::ui::desktop {
namespace {
QString token(std::string_view label) {
  auto name=QString::fromUtf8(label.data(),static_cast<qsizetype>(label.size())).trimmed().left(64);
  for(auto& c:name) if(c.unicode()<32 || QStringLiteral("<>:\"/\\|?*{}").contains(c)) c=QChar('_');
  while(name.endsWith(' ') || name.endsWith('.')) name.chop(1);
  if(name.isEmpty()) name=QStringLiteral("Untitled");
  const auto device=name.section('.',0,0).toUpper();
  if(device=="CON" || device=="PRN" || device=="AUX" || device=="NUL" ||
      (device.size()==4 && (device.startsWith("COM") || device.startsWith("LPT")) && device[3]>='1' && device[3]<='9'))
    name.prepend('_');
  return name;
}
}
std::filesystem::path output_filename_stem(std::string_view artboard,std::string_view setting,
    std::string_view pattern,std::string_view channel,bool several_channels) {
  auto name=QString::fromUtf8(pattern.data(),static_cast<qsizetype>(pattern.size())).trimmed();
  if(several_channels && !name.contains(QStringLiteral("{channel}"))) name+=QStringLiteral("_{channel}");
  name.replace(QStringLiteral("{artboard}"),token(artboard));
  name.replace(QStringLiteral("{setting}"),token(setting));
  name.replace(QStringLiteral("{channel}"),channel.empty()?QString():token(channel));
  if(name.isEmpty() || name.size()>180 || name.endsWith('.') || name.endsWith(' '))
    throw std::runtime_error("Enter a filename stem (up to 180 characters), or use {artboard}-{setting}");
  for(const auto c:name) if(c.unicode()<32 || QStringLiteral("<>:\"/\\|?*{}").contains(c))
    throw std::runtime_error("Filename must be a plain stem; supported tokens are {artboard}, {setting} and {channel}");
  return std::filesystem::path(name.toStdU16String());
}
std::string output_filename_error(std::string_view pattern) {
  try {
    (void)output_filename_stem("artboard","setting",pattern,"channel");
  } catch(const std::exception& error) {
    return error.what();
  }
  return {};
}
OutputPathParts split_output_path(std::string_view text) {
  auto path=QDir::fromNativeSeparators(QString::fromUtf8(text.data(),static_cast<qsizetype>(text.size())).trimmed());
#ifndef _WIN32
  path.replace('\\','/');
#endif
  OutputPathParts parts;
  const auto slash=path.lastIndexOf('/');
  auto file=path.mid(slash+1);
  if(slash>=0) {
    auto directory=path.left(slash);
    // Keep the root of "/name" and "C:/name".
    if(directory.isEmpty() || directory.endsWith(':')) directory+='/';
    parts.directory=directory.toStdString();
  }
  // Tokens hold no dots, so the last dot outside braces starts the extension.
  const auto dot=file.lastIndexOf('.');
  if(dot>0 && dot>file.lastIndexOf('}')) {
    parts.extension=file.mid(dot+1).toLower().toStdString();
    file.truncate(dot);
  }
  parts.filename=file.toStdString();
  return parts;
}
std::string join_output_path(std::string_view directory,std::string_view filename,std::string_view extension) {
  auto name=QString::fromUtf8(filename.data(),static_cast<qsizetype>(filename.size()));
  if(!extension.empty()) name+='.'+QString::fromUtf8(extension.data(),static_cast<qsizetype>(extension.size()));
  if(directory.empty()) return name.toStdString();
  const auto folder=QString::fromUtf8(directory.data(),static_cast<qsizetype>(directory.size()));
  return QDir::toNativeSeparators(QDir(folder).filePath(name)).toStdString();
}
std::optional<core::RasterExportPreset> preset_for_output_extension(core::RasterExportPreset current,
    std::string_view extension) {
  using core::OutputFormat;
  if(extension==core::output_extension(current)) return current;
  if(extension=="png") current.format=OutputFormat::png;
  else if(extension=="jpeg" || extension=="jpg") current.format=OutputFormat::jpeg;
  else if(extension=="exr") current.format=OutputFormat::exr;
  else if(extension=="tiff" || extension=="tif") current.format=OutputFormat::tiff;
  else if(extension=="svg") current.format=OutputFormat::svg;
  else if(extension=="pdf") current.format=OutputFormat::pdf;
  else if(extension=="webm" || extension=="mp4") {
    current.format=OutputFormat::av1;
    current.av1.container=extension=="mp4"?core::Av1Container::mp4:core::Av1Container::webm;
  } else return std::nullopt;
  return current;
}
std::filesystem::path output_channel_destination(const std::filesystem::path& destination,
    std::string_view channel,bool several_channels,bool has_extension) {
  if(channel.empty()) return destination;
  const auto file=QString::fromStdU16String(destination.filename().u16string());
  const auto dot=has_extension?file.lastIndexOf('.'):-1;
  auto stem=dot>0?file.left(dot):file;
  const auto extension=dot>0?file.mid(dot):QString();
  if(stem.contains(QStringLiteral("{channel}"))) stem.replace(QStringLiteral("{channel}"),token(channel));
  else if(several_channels) stem+=QStringLiteral("_")+token(channel);
  else return destination;
  return destination.parent_path()/std::filesystem::path((stem+extension).toStdU16String());
}
}
