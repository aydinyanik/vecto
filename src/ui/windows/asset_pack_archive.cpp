#include "asset_pack_archive.hpp"
#include <QtCore/QSet>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>

extern "C" bool vecto_asset_inflate(const unsigned char*, std::size_t, bool, std::size_t,
    bool (*)(const void*), const void*, unsigned char**, std::size_t*);
extern "C" void vecto_asset_inflate_free(unsigned char*, std::size_t);

namespace vecto::ui::windows {
namespace {
constexpr qsizetype kLimit = 256 * 1024 * 1024;
void require(bool valid) { if (!valid) throw std::runtime_error("Invalid or oversized icon archive"); }
bool canceled(const void* stop) { return static_cast<const std::stop_token*>(stop)->stop_requested(); }
void check(std::stop_token stop) { if (stop.stop_requested()) throw std::runtime_error("Icon pack operation cancelled"); }
QByteArray inflate(const QByteArray& bytes, bool gzip, qsizetype limit, std::stop_token stop) {
  unsigned char* output{};
  std::size_t size{};
  check(stop);
  require(vecto_asset_inflate(reinterpret_cast<const unsigned char*>(bytes.constData()),
      static_cast<std::size_t>(bytes.size()), gzip, static_cast<std::size_t>(limit), canceled, &stop, &output, &size));
  const auto release = [size](unsigned char* value) { vecto_asset_inflate_free(value, size); };
  const std::unique_ptr<unsigned char, decltype(release)> owned(output, release);
  check(stop);
  return QByteArray(reinterpret_cast<const char*>(output), static_cast<qsizetype>(size));
}
QString path(const QByteArray& bytes) {
  const auto value = QString::fromUtf8(bytes);
  require(!value.isEmpty() && value.size() <= 1024 && !value.startsWith('/') && !value.contains('\\') && !value.contains(QChar(0)));
  for (const auto& part : value.split('/')) require(part != ".." && !part.contains(':'));
  return value;
}
QByteArray field(const QByteArray& bytes, qsizetype start, qsizetype count) {
  const auto result = bytes.mid(start, count);
  const auto end = result.indexOf('\0');
  return end < 0 ? result : result.left(end);
}
qsizetype octal(const QByteArray& bytes) {
  bool ok{};
  const auto value = bytes.trimmed().toULongLong(&ok, 8);
  require(ok && value <= static_cast<qulonglong>(kLimit));
  return static_cast<qsizetype>(value);
}
void tar(const QByteArray& bytes, std::stop_token stop, const IconArchiveVisitor& visit) {
  QSet<QString> names;
  QString extended;
  qsizetype offset{};
  unsigned count{};
  while (offset + 512 <= bytes.size()) {
    check(stop);
    const auto header = bytes.mid(offset, 512);
    if (header == QByteArray(512, '\0')) return;
    require(++count <= 100000);
    qsizetype sum{};
    for (qsizetype i = 0; i < 512; ++i) sum += i >= 148 && i < 156 ? 32 : static_cast<unsigned char>(header[i]);
    require(sum == octal(field(header, 148, 8)));
    const auto size = octal(field(header, 124, 12));
    const auto begin = offset + 512;
    require(size <= bytes.size() - begin);
    const auto type = header[156];
    auto name = field(header, 0, 100);
    const auto prefix = field(header, 345, 155);
    if (!prefix.isEmpty() && header.mid(257, 5) == "ustar") name.prepend(prefix + '/');
    offset = begin + ((size + 511) / 512) * 512;
    require(offset <= bytes.size());
    if (type == 'L') {
      require(size <= 1024);
      extended = path(field(bytes, begin, size));
    } else if (type == 'x' || type == 'g') {
      require(size <= 65536);
      const auto pax = bytes.mid(begin, size);
      qsizetype pos{};
      while (pos < pax.size()) {
        const auto space = pax.indexOf(' ', pos);
        require(space > pos);
        bool ok{};
        const auto length = pax.mid(pos, space - pos).toLongLong(&ok);
        require(ok && length > space - pos + 1 && length <= pax.size() - pos);
        const auto record = pax.mid(space + 1, pos + length - space - 2);
        if (record.startsWith("path=")) extended = path(record.mid(5));
        pos += length;
      }
    } else {
      const auto filename = extended.isEmpty() ? path(name) : extended;
      extended.clear();
      if (type != '0' && type != '\0') continue;
      require(!names.contains(filename)); names.insert(filename);
      visit(filename, QByteArray::fromRawData(bytes.constData() + begin, size));
    }
  }
  require(false);
}
std::uint32_t integer(const QByteArray& bytes, qsizetype at, int width) {
  require(at >= 0 && at + width <= bytes.size());
  std::uint32_t result{};
  for (int i = 0; i < width; ++i) result |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
  return result;
}
std::uint32_t crc32(const QByteArray& bytes) {
  std::uint32_t crc = 0xffffffffU;
  for (const auto c : bytes) {
    crc ^= static_cast<unsigned char>(c);
    for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1)));
  }
  return ~crc;
}
void zip(const QByteArray& bytes, std::stop_token stop, const IconArchiveVisitor& visit,
    qsizetype file_limit = 16 * 1024 * 1024, const std::function<bool(const QString&)>& select = {}) {
  const auto end = bytes.lastIndexOf(QByteArray("PK\5\6", 4));
  require(end >= 0 && integer(bytes, end + 4, 4) == 0 && end + 22 + integer(bytes, end + 20, 2) == bytes.size());
  const auto count = integer(bytes, end + 10, 2);
  require(count == integer(bytes, end + 8, 2));
  qsizetype at = integer(bytes, end + 16, 4), total{};
  const auto directory_end = at + integer(bytes, end + 12, 4);
  require(directory_end == end);
  QSet<QString> names;
  for (std::uint32_t i = 0; i < count; ++i) {
    check(stop);
    require(integer(bytes, at, 4) == 0x02014b50 && (integer(bytes, at + 8, 2) & 1) == 0);
    const auto method = integer(bytes, at + 10, 2), crc = integer(bytes, at + 16, 4);
    const auto compressed = integer(bytes, at + 20, 4), size = integer(bytes, at + 24, 4);
    const auto name_size = integer(bytes, at + 28, 2);
    const auto local = static_cast<qsizetype>(integer(bytes, at + 42, 4));
    require(at + 46 + name_size <= directory_end);
    const auto filename = path(bytes.mid(at + 46, name_size));
    at += 46 + name_size + integer(bytes, at + 30, 2) + integer(bytes, at + 32, 2);
    require(at <= directory_end && !names.contains(filename)); names.insert(filename);
    require(integer(bytes, local, 4) == 0x04034b50 && integer(bytes, local + 8, 2) == method);
    const auto begin = local + 30 + integer(bytes, local + 26, 2) + integer(bytes, local + 28, 2);
    require(begin + compressed <= directory_end);
    if (select && !select(filename)) continue;
    require(size <= file_limit);
    total += size; require(total <= kLimit);
    if (filename.endsWith('/')) { require(size == 0); continue; }
    auto data = bytes.mid(begin, compressed);
    require(method == 0 || method == 8);
    if (method == 8) data = inflate(data, false, size, stop);
    require(data.size() == size && crc32(data) == crc);
    visit(filename, data);
  }
  require(at == directory_end);
}
}  // namespace

QByteArray inflate_asset_gzip(const QByteArray& bytes, qsizetype limit, std::stop_token stop) {
  return inflate(bytes, true, limit, stop);
}

void visit_icon_archive(const QByteArray& bytes, bool is_zip, std::stop_token stop, const IconArchiveVisitor& visit) {
  require(!bytes.isEmpty() && bytes.size() <= 64 * 1024 * 1024);
  if (is_zip) zip(bytes, stop, visit);
  else tar(inflate(bytes, true, kLimit, stop), stop, visit);
}
void visit_runtime_archive(const QByteArray& bytes, bool is_zip, std::stop_token stop,
    const std::function<bool(const QString&)>& select, const IconArchiveVisitor& visit) {
  require(!bytes.isEmpty() && bytes.size() <= 128 * 1024 * 1024);
  if (is_zip) zip(bytes, stop, visit, kLimit, select);
  else tar(inflate(bytes, true, kLimit, stop), stop, [&](const auto& name, const auto& data) {
    if (select(name)) visit(name, data);
  });
}
}  // namespace vecto::ui::windows
