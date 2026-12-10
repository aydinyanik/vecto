#include "vecto/image_io/image_io.hpp"
#include "image_io_internal.hpp"
#include "staged_source.hpp"
#include "icc_profile.hpp"
#include "cmyk_codec.hpp"
#include "psd_input.hpp"
#include "byte_source.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/core/half_float.hpp"
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cmath>
#include <cctype>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace vecto::image_io {
namespace {
using detail::oriented_index;
std::string decode_hint(std::span<const std::uint8_t> bytes, std::string_view hint) {
  if (hint != "source") return std::string(hint);
  // OIIO 3.1 disables probing every reader by default. Recognize common magic
  // without changing that process-global policy; other formats use their hint.
  if (bytes.size() >= 8 && std::memcmp(bytes.data(), "\211PNG\r\n\032\n",8) == 0) return "source.png";
  if (bytes.size() >= 3 && bytes[0] == 255 && bytes[1] == 216 && bytes[2] == 255) return "source.jpg";
  if (bytes.size() >= 4 && bytes[0] == 0x76 && bytes[1] == 0x2f && bytes[2] == 0x31 && bytes[3] == 1)
    return "source.exr";
  if (bytes.size() >= 4 && ((bytes[0] == 'I' && bytes[1] == 'I') ||
      (bytes[0] == 'M' && bytes[1] == 'M'))) return "source.tif";
  throw std::runtime_error("A filename extension is required to select this image codec");
}
// Compiles (or reuses from the bounded shared cache) source-profile -> working on
// this decode worker. Relative colorimetric without BPC; see the ICC-003 contract.
// CMYK samples (ICC-005) need a CMYK source profile, RGB samples an RGB one.
std::shared_ptr<const color::icc::Transform> custom_source(std::span<const std::uint8_t> icc,
                                                          std::string& error, bool cmyk = false) {
  try {
    const auto profile = color::icc::load({icc.begin(), icc.end()});
    if (cmyk ? !profile->info.cmyk_source : !profile->info.rgb_source) {
      error = !profile->info.unsupported_reason.empty() ? profile->info.unsupported_reason :
          cmyk ? "not a CMYK input profile" : "not an RGB input profile";
      return {};
    }
    return color::icc::shared_transform_cache().get({.source{profile}, .destination{}, .proof{}});
  } catch (const std::exception& failure) {
    error = failure.what();
    return {};
  }
}
}

std::string codec_inventory() {
  detail::initialize_codec_runtime();
  return OIIO::get_string_attribute("format_list");
}
std::string extension_inventory() {
  detail::initialize_codec_runtime();
  return OIIO::get_string_attribute("extension_list");
}

namespace {
std::string utf8(const std::filesystem::path& path) {  // OIIO paths are UTF-8 on every platform.
  const auto text = path.u8string();
  return {reinterpret_cast<const char*>(text.data()), text.size()};
}
// One decode of a source held in memory or read from its file (`path`), through `io`.
DecodedImage decode_source(const detail::ByteSource& source, OIIO::Filesystem::IOProxy& io,
                           const std::filesystem::path* path, InputSpace input, Limits limits, std::stop_token stop,
                           std::string_view filename_hint, PixelStorage storage, std::uint32_t subimage,
                           InputAlpha alpha_mode, const DecodedRow* rows = nullptr,
                           const RowSelector* select = nullptr) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  if (input != InputSpace::automatic && input != InputSpace::assign_srgb &&
      input != InputSpace::assign_linear_srgb)
    throw std::runtime_error("Unsupported input interpretation");
  if (alpha_mode != InputAlpha::automatic && alpha_mode != InputAlpha::straight &&
      alpha_mode != InputAlpha::premultiplied && alpha_mode != InputAlpha::ignore)
    throw std::runtime_error("Unsupported alpha interpretation");
  OIIO::ImageSpec config;
  config.attribute("oiio:UnassociatedAlpha", 1);
  config.attribute("oiio:Threads", 1);
  const auto hint = decode_hint(source.bytes(0, std::size_t(std::min<std::uint64_t>(source.size(), 16))), filename_hint);
  const auto dot = hint.find_last_of('.');
  auto extension = hint.substr(dot == std::string::npos ? 0 : dot+1);
  if (extension.empty() || !std::ranges::all_of(extension,[](unsigned char c){ return std::isalnum(c)!=0; }))
    throw std::runtime_error("Invalid image format hint");
  std::ranges::transform(extension,extension.begin(),[](unsigned char c){ return char(std::tolower(c)); });
  // Request a format prototype without opening a linked path or probing unrelated
  // codecs. The reader is opened once against the immutable accepted bytes.
  detail::StagedSource staged;
  // Photoshop RGB/grayscale documents use the Vecto reader, which also accepts
  // the empty folder and layer records the OIIO plugin rejects.
  std::unique_ptr<OIIO::ImageInput> reader;
  if (extension == "psd" || extension == "psb") reader = detail::make_psd_input(source);
  if (!reader) reader = OIIO::ImageInput::create(extension);
  if (!reader) throw std::runtime_error("Image codec is unavailable: " + extension);
  if (std::string_view(reader->format_name()) == "null")
    throw std::runtime_error("The null utility is not a source image format");
  std::string filename = "source." + extension;
  if (reader->supports("ioproxy")) {
    reader->set_ioproxy(&io);
    OIIO::Filesystem::IOProxy* proxy = &io;
    config.attribute("oiio:ioproxy",OIIO::TypeDesc::PTR,&proxy);
  } else {
    filename = path ? utf8(*path) : staged.write(source.memory(),extension,stop);
  }
  OIIO::ImageSpec opened;
  if (!reader->open(filename,opened,config))
    throw std::runtime_error("Image decode failed: " + reader->geterror());
  reader->threads(1);
  const int image = static_cast<int>(std::min<std::uint32_t>(subimage, 65535));
  if (image && !reader->seek_subimage(image,0))
    throw std::runtime_error("The requested source layer is unavailable");
  // ICC-005: CMYK keeps its ink samples until the one CMYK -> working transform.
  // OIIO converts CMYK JPEG (and non-raw TIFF) to RGB itself, so JPEG ink comes
  // from libjpeg and a CMYK TIFF is reopened with oiio:RawColor.
  std::optional<detail::CmykJpeg> cmyk_jpeg;
  if (std::string_view(reader->format_name()) == "jpeg") {
    // libjpeg reads the ink from memory: a JPEG on disk is read once for it.
    std::vector<std::uint8_t> loaded;
    auto bytes = source.memory();
    if (bytes.empty()) { loaded = source.bytes(0, static_cast<std::size_t>(source.size())); bytes = loaded; }
    cmyk_jpeg = detail::decode_cmyk_jpeg(bytes, limits, stop);
  }
  const bool tiff = std::string_view(reader->format_name()) == "tiff";
  const auto tiff_color_space = reader->spec().get_string_attribute("tiff:ColorSpace");
  const bool cmyk_tiff = tiff && tiff_color_space == "CMYK";
  // OIIO already reads a "color separated" TIFF as raw samples, with extra samples kept apart.
  std::optional<detail::CmykTiffExtraSamples> cmyk_extra_samples;
  if (tiff && tiff_color_space == "color separated")
    cmyk_extra_samples = detail::read_cmyk_tiff_extra_samples(source, std::uint32_t(image));
  if (cmyk_tiff) {
    config.attribute("oiio:RawColor", 1);
    if (!reader->close() || !reader->open(filename, opened, config) || (image && !reader->seek_subimage(image,0)))
      throw std::runtime_error("CMYK TIFF decode failed: " + reader->geterror());
    reader->threads(1);
  }
  const bool cmyk = cmyk_jpeg || cmyk_tiff || cmyk_extra_samples;
  const auto spec = reader->spec();
  // Only a TIFF may store samples past color and alpha (Photoshop saved selections, spot
  // channels). They are not shown: the image is its color and, when tagged, its alpha.
  if (spec.deep || spec.depth != 1 || spec.width <= 0 || spec.height <= 0 ||
      spec.nchannels < 1 || (spec.nchannels > 4 && !tiff) ||
      (!cmyk && !spec.get_string_attribute("jpeg:ColorSpace").empty()) ||
      (cmyk_jpeg && (cmyk_jpeg->width != std::uint32_t(spec.width) || cmyk_jpeg->height != std::uint32_t(spec.height))) ||
      (tiff_color_space == "color separated" && !cmyk_extra_samples) ||  // Multi-ink.
      (cmyk_tiff && spec.nchannels != 4))
    throw std::runtime_error("A flat RGB, gray or CMYK image is required; deep, volume and multi-ink layouts are unavailable");
  // Extra samples can bring a gray TIFF to three channels, so its own color model decides.
  const int photometric = tiff ? spec.get_int_attribute("tiff:PhotometricInterpretation", -1) : -1;
  const bool gray = !cmyk && (spec.nchannels <= 2 || photometric == 0 || photometric == 1);
  const bool alpha = !cmyk && spec.alpha_channel >= 0;
  const int color_channels = cmyk ? 4 : gray ? 1 : 3;
  // Samples read per pixel: through alpha, which a TIFF may store after extra samples.
  const int channels = alpha ? spec.alpha_channel + 1 : color_channels;
  if (!cmyk && (spec.nchannels < channels || (alpha && spec.alpha_channel < color_channels) ||
      (!tiff && spec.nchannels != channels)))
    throw std::runtime_error("Unsupported image channel layout");
  DecodedImage result;
  auto& m = result.metadata;
  m.source_width = static_cast<std::uint32_t>(spec.width);
  m.source_height = static_cast<std::uint32_t>(spec.height);
  // Rows are read one at a time, a tiled image one row of tiles at a time. A scanline
  // OpenEXR is read in bands of 256 rows: OIIO decompresses a whole chunk (up to 256
  // rows for DWAB) for every read, so single rows would decode each chunk once per row.
  // Every OpenEXR chunk height (1, 16, 32 or 256) divides the band, so bands start on chunks.
  const bool exr_bands = spec.tile_width <= 0 && std::string_view(reader->format_name()) == "openexr";
  const int band_rows = spec.tile_width > 0 ? std::max(1, spec.tile_height)
      : exr_bands ? std::min(256, std::max(1, spec.height)) : 1;
  const bool banded = spec.tile_width > 0 || exr_bands;
  // Three conversion rows, plus the band of rows or tiles a banded image is read in.
  const auto staging = std::uint64_t(spec.width) * (3 * sizeof(color::Pixel) +
      (banded ? std::uint64_t(band_rows) * std::uint64_t(channels) * sizeof(float) : 0));
  const auto count = detail::decode_pixel_count(m.source_width, m.source_height, limits,
                                                storage == PixelStorage::half, staging);
  m.orientation = spec.get_int_attribute("Orientation", 1);
  if (m.orientation < 1 || m.orientation > 8)
    throw std::runtime_error("Unsupported image orientation");
  m.width = m.orientation >= 5 ? m.source_height : m.source_width;
  m.height = m.orientation >= 5 ? m.source_width : m.source_height;
  m.channels = color_channels + (alpha ? 1 : 0);
  m.format = reader->format_name();
  m.data_x = spec.x; m.data_y = spec.y;
  m.full_x = spec.full_x; m.full_y = spec.full_y;
  m.full_width = spec.full_width; m.full_height = spec.full_height;
  m.reported_space = spec.get_string_attribute("oiio:ColorSpace");
  if (const auto* profile = spec.find_attribute("ICCProfile")) {
    const auto size = profile->type().size();
    if (size > limits.source_bytes) throw std::runtime_error("Embedded profile exceeds byte limit");
    const auto* data = static_cast<const std::uint8_t*>(profile->data());
    m.icc_profile.assign(data, data + size);
  }
  const bool supported_space = m.reported_space.empty() || m.reported_space == "sRGB" ||
      m.reported_space == "srgb_rec709_scene";
  const bool floating = spec.format == OIIO::TypeDesc::FLOAT || spec.format == OIIO::TypeDesc::HALF ||
      spec.format == OIIO::TypeDesc::DOUBLE;
  std::optional<core::ColorProfile> embedded;
  // A custom RGB profile routes through the ICC adapter; built-ins stay analytic/OCIO.
  std::shared_ptr<const color::icc::Transform> custom;
  std::string custom_error;
  if (!m.icc_profile.empty()) {
    try {
      const auto info = color::icc::inspect(m.icc_profile);
      m.profile_sha256 = info.sha256; m.profile_description = info.description;
    } catch (const std::exception& error) { custom_error = error.what(); }
  }
  if (cmyk) {
    // Only the embedded CMYK profile resolves ink; RGB assignments cannot apply.
    std::string error = input != InputSpace::automatic ? "RGB input assignments do not apply to CMYK" :
        m.icc_profile.empty() ? "untagged CMYK" : custom_error;
    if (error.empty()) custom = custom_source(m.icc_profile, error, true);
    if (!custom) {
      m.warning = "Unsupported CMYK image (" + error + "); an embedded CMYK ICC input profile is required";
      detail::cancelled(stop);
      return result;
    }
    m.interpretation = Interpretation::tagged_cmyk;
    // CMYK decodes opaque, so the file's transparency must not vanish without a word.
    if (cmyk_extra_samples && cmyk_extra_samples->transparency)
      m.warning = "CMYK TIFF transparency is ignored; shown opaque";
  } else if (input == InputSpace::assign_linear_srgb) {
    m.interpretation = Interpretation::assigned_linear_srgb;
  } else if (input == InputSpace::assign_srgb) {
    m.interpretation = Interpretation::assigned_srgb;
    if (!m.icc_profile.empty()) m.warning = "Embedded profile overridden by assigned sRGB";
  } else if (const auto profile = m.icc_profile.empty() || floating || m.format == "openexr" ?
                 std::nullopt : detail::identify_icc_profile(m.icc_profile)) {
    embedded = *profile;
    m.interpretation = *profile == core::ColorProfile::adobe_rgb ? Interpretation::tagged_adobe_rgb :
        *profile == core::ColorProfile::display_p3 ? Interpretation::tagged_display_p3 : Interpretation::tagged_srgb;
  } else if (!m.icc_profile.empty() && custom_error.empty() && !gray && !floating && m.format != "openexr" &&
             (custom = custom_source(m.icc_profile, custom_error))) {
    m.interpretation = Interpretation::tagged_icc;
  } else if (!m.icc_profile.empty() || !supported_space || floating || m.format == "openexr") {
    m.warning = !m.icc_profile.empty() ? "Unsupported input profile" +
        (custom_error.empty() ? std::string() : " (" + custom_error + ")") + "; assign sRGB to resolve" :
        "Assign an explicit input color space";
    detail::cancelled(stop);
    return result;
  } else {
    // OIIO supplies an sRGB default for untagged JPEGs too. Do not present that
    // default as proof of an embedded tag; PNG sRGB detection is checked below.
    bool tagged = false;
    // Chunk headers only, read where they lie; sRGB precedes the image data.
    if (m.format == "png") {
      std::array<std::uint8_t, 8> p{};
      for (std::uint64_t offset = 8; offset + 12 <= source.size();) {
        source.read_exact(offset, p);
        const auto n = (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
            (std::uint32_t(p[2]) << 8) | p[3];
        if (n > source.size() - offset - 12 || std::memcmp(p.data() + 4, "IDAT", 4) == 0) break;
        if (std::memcmp(p.data() + 4, "sRGB", 4) == 0 && n == 1) tagged = true;
        offset += std::uint64_t(n) + 12;
      }
    }
    // EXIF ColorSpace=1 is an explicit sRGB tag, unlike OIIO's default label.
    if (m.format == "jpeg" && spec.get_int_attribute("Exif:ColorSpace", -1) == 1) tagged = true;
    m.interpretation = tagged ? Interpretation::tagged_srgb : Interpretation::assumed_srgb;
    if (!tagged) m.warning = "Assumed sRGB";
  }
  const bool half = storage == PixelStorage::half;
  // Unrotated rows can go straight to the caller; rotation needs the whole image.
  const bool streamed = rows && !half && m.orientation == 1;
  if (half) result.half_pixels.resize(count);
  else if (!streamed) result.pixels.resize(count);
  std::vector<float> row(static_cast<std::size_t>(spec.width) * channels);
  std::vector<color::Pixel> rgba(spec.width);
  std::vector<std::uint8_t> light(spec.width);  // Zero-alpha premultiplied pixels in this row.
  std::vector<float> tiles;  // One row of tiles, or one band of scanlines.
  if (banded) tiles.resize(std::size_t(spec.width) * std::size_t(band_rows) * channels);
  color::Processor conversion(color::Direction::srgb_to_working);
  // The pinned DDS plugin returns straight samples (including unassociation
  // of legacy DXT2/4) without publishing oiio:UnassociatedAlpha.
  // Ignore keeps the stored RGB and makes the image opaque.
  const bool coverage = alpha && alpha_mode != InputAlpha::ignore;
  const bool associated = coverage && (alpha_mode == InputAlpha::premultiplied ||
      (alpha_mode == InputAlpha::automatic && m.format != "dds" &&
       spec.get_int_attribute("oiio:UnassociatedAlpha", 0) != 1));
  const bool linear_input = input == InputSpace::assign_linear_srgb;
  // A streamed caller may sample: only its rows are read and only its columns converted.
  RowSelection selection;
  if (streamed && select && *select) selection = (*select)(m);
  const auto inside = [](const std::vector<std::uint32_t>& values, int size) {
    return std::ranges::adjacent_find(values, std::greater_equal<>()) == values.end() &&
        (values.empty() || values.back() < std::uint32_t(size));
  };
  if (!inside(selection.rows, spec.height) || !inside(selection.columns, spec.width))
    throw std::runtime_error("Invalid row selection");
  const int out_width = selection.columns.empty() ? spec.width : int(selection.columns.size());
  rgba.resize(std::size_t(out_width));
  light.resize(std::size_t(out_width));
  std::size_t next_row = 0;
  int loaded_band = -1;
  for (int y = 0; y < spec.height; ++y) {
    detail::cancelled(stop);
    if (!selection.rows.empty()) {
      if (next_row == selection.rows.size()) break;
      if (std::uint32_t(y) != selection.rows[next_row]) continue;
      ++next_row;
    }
    if (cmyk_jpeg) {
      std::copy_n(cmyk_jpeg->ink.begin() + static_cast<std::size_t>(y)*row.size(),row.size(),row.begin());
    } else if (!tiles.empty()) {
      const int band = y / band_rows;
      if (band != loaded_band) {
        const int first = band * band_rows;
        const int last = spec.y + std::min(spec.height, first + band_rows);
        if (exr_bands) {
          if (!reader->read_scanlines(image, 0, spec.y + first, last, spec.z, 0, channels,
                                      OIIO::TypeDesc::FLOAT, tiles.data()))
            throw std::runtime_error("Image decode failed: " + reader->geterror());
        } else if (!reader->read_tiles(image, 0, spec.x, spec.x + spec.width, spec.y + first,
                                last, spec.z, spec.z + 1, 0, channels,
                                OIIO::TypeDesc::FLOAT, tiles.data())) {
          throw std::runtime_error("Tiled image decode failed: " + reader->geterror());
        }
        loaded_band = band;
      }
      std::copy_n(tiles.begin() + static_cast<std::ptrdiff_t>(std::size_t(y % band_rows) * row.size()), row.size(),
                  row.begin());
    } else if (!reader->read_scanlines(image, 0, y + spec.y, y + spec.y + 1, spec.z,
                              0, channels, OIIO::TypeDesc::FLOAT, row.data()))
      throw std::runtime_error("Image decode failed: " + reader->geterror());
    // Selected columns move to the front, in order (each moves left or stays).
    for (std::size_t i = 0; i < selection.columns.size(); ++i)
      std::copy_n(row.begin() + std::ptrdiff_t(std::size_t(selection.columns[i]) * channels), channels,
                  row.begin() + std::ptrdiff_t(i * std::size_t(channels)));
    if (cmyk) {
      for (auto& pixel : rgba) pixel = {0, 0, 0, 1};
      custom->cmyk_to_rgb(std::span(row).first(std::size_t(out_width) * channels), rgba);
    } else {
      for (int x = 0; x < out_width; ++x) {
        const auto i = static_cast<std::size_t>(x) * channels;
        rgba[x] = {row[i], row[i + (gray ? 0 : 1)], row[i + (gray ? 0 : 2)],
                   coverage ? row[i + spec.alpha_channel] : 1.0F};
      }
      // Zero-alpha premultiplied RGB is light without coverage: it converts as an
      // opaque color (converters discard zero alpha) instead of being discarded.
      if (associated && !linear_input) for (int x = 0; x < out_width; ++x) {
        auto& pixel = rgba[x];
        light[x] = pixel[3] <= 0;
        if (light[x]) pixel[3] = 1;
        else for (int c = 0; c < 3; ++c) pixel[c] /= pixel[3];
      }
      // Built-in wide-gamut sources convert analytically and unclamped, so colors
      // outside sRGB keep negative or above-one linear-sRGB working components.
      if (custom) {
        custom->apply(rgba);
      } else if (embedded && *embedded != core::ColorProfile::srgb) {
        const auto space = core::profile_color_space(*embedded, false);
        for (auto& pixel : rgba) {
          const auto c = core::color_in_space({pixel[0], pixel[1], pixel[2], 1, space}, core::ColorSpace::linear_srgb);
          pixel = {float(c.red), float(c.green), float(c.blue), pixel[3]};
        }
      } else if (!linear_input) conversion.apply(rgba);
      if (associated && !linear_input)
        for (int x = 0; x < out_width; ++x) if (light[x]) rgba[x][3] = 0;
    }
    for (int x = 0; x < out_width; ++x) {
      auto pixel = rgba[x];
      if (detail::mark_nonfinite(pixel)) {
        ++result.nonfinite_pixels;
        if (streamed) rgba[x] = pixel;
        else if (half) result.half_pixels[oriented_index(x, y, m)].fill(detail::half_nan);
        else result.pixels[oriented_index(x, y, m)] = pixel;
        continue;
      }
      if (pixel[3] < 0 || pixel[3] > 1) throw std::runtime_error("Image alpha is outside [0,1]");
      if (!associated || (!linear_input && pixel[3] > 0))
        for (int c = 0; c < 3; ++c) pixel[c] *= pixel[3];
      if (pixel[3] == 0 && !associated) pixel = {};
      if (streamed) rgba[x] = pixel;
      else if (half) result.half_pixels[oriented_index(x, y, m)] = {core::float_to_half(pixel[0]),
          core::float_to_half(pixel[1]), core::float_to_half(pixel[2]), core::float_to_half(pixel[3])};
      else result.pixels[oriented_index(x, y, m)] = pixel;
    }
    if (streamed) (*rows)(m, static_cast<std::uint32_t>(y), rgba);
  }
  if (!reader->close()) throw std::runtime_error("Image close failed: " + reader->geterror());
  detail::cancelled(stop);
  return result;
}
}  // namespace

DecodedImage decode(std::span<const std::uint8_t> original, InputSpace input,
                    Limits limits, std::stop_token stop, std::string_view filename_hint, PixelStorage storage,
                    std::uint32_t subimage, InputAlpha alpha_mode) {
  if (original.empty() || original.size() > limits.source_bytes)
    throw std::runtime_error("Image source exceeds the configured byte limit or is empty");
  detail::MemorySource source(original);
  OIIO::Filesystem::IOMemReader memory(original.data(), original.size());
  return decode_source(source, memory, nullptr, input, limits, stop, filename_hint, storage, subimage, alpha_mode);
}

DecodedImage decode_rows(std::span<const std::uint8_t> original, const DecodedRow& row, InputSpace input,
                         Limits limits, std::stop_token stop, std::string_view filename_hint,
                         const RowSelector& select) {
  if (original.empty() || original.size() > limits.source_bytes)
    throw std::runtime_error("Image source exceeds the configured byte limit or is empty");
  detail::MemorySource source(original);
  OIIO::Filesystem::IOMemReader memory(original.data(), original.size());
  return decode_source(source, memory, nullptr, input, limits, stop, filename_hint, PixelStorage::float32, 0,
                       InputAlpha::automatic, &row, &select);
}

DecodedImage decode_rows(const std::filesystem::path& path, const DecodedRow& row, InputSpace input,
                         Limits limits, std::stop_token stop, std::string_view filename_hint,
                         const RowSelector& select) {
  detail::FileSource source(path);
  if (!source.size()) throw std::runtime_error("Image source is empty");
  OIIO::Filesystem::IOFile file(utf8(path), OIIO::Filesystem::IOProxy::Read);
  if (!file.opened()) throw std::runtime_error("Missing or unreadable source — use Relink Image to repair");
  return decode_source(source, file, &path, input, limits, stop, filename_hint, PixelStorage::float32, 0,
                       InputAlpha::automatic, &row, &select);
}

DecodedImage decode(const std::filesystem::path& path, InputSpace input, Limits limits, std::stop_token stop,
                    std::string_view filename_hint, PixelStorage storage, std::uint32_t subimage, InputAlpha alpha_mode) {
  detail::FileSource source(path);
  if (!source.size()) throw std::runtime_error("Image source is empty");
  OIIO::Filesystem::IOFile file(utf8(path), OIIO::Filesystem::IOProxy::Read);
  if (!file.opened()) throw std::runtime_error("Missing or unreadable source — use Relink Image to repair");
  return decode_source(source, file, &path, input, limits, stop, filename_hint, storage, subimage, alpha_mode);
}

DecodedImage decode_untagged_srgb8(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height,
                                   std::size_t stride, bool alpha, Limits limits, std::stop_token stop) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  DecodedImage result;
  auto& m = result.metadata;
  const auto staging = std::uint64_t(width) * (3 * sizeof(color::Pixel));
  const auto count = detail::decode_pixel_count(width, height, limits, true, staging);
  if (stride < std::size_t(width) * 4 || rgba.size() < stride * std::size_t(height))
    throw std::runtime_error("Image rows are smaller than their dimensions");
  m.source_width = m.width = width;
  m.source_height = m.height = height;
  m.channels = alpha ? 4 : 3;
  m.format = "png";
  m.full_width = int(width);
  m.full_height = int(height);
  m.interpretation = Interpretation::assumed_srgb;
  m.warning = "Assumed sRGB";
  result.half_pixels.resize(count);

  const color::Processor conversion(color::Direction::srgb_to_working);
  constexpr std::uint32_t band_rows = 64;
  const std::uint32_t bands = (height + band_rows - 1) / band_rows;
  const auto workers = std::clamp<std::size_t>(std::min(std::thread::hardware_concurrency(), 32U), 1, bands);
  std::atomic<std::uint32_t> next{};
  std::atomic<bool> failed{};
  std::exception_ptr error;
  std::mutex error_mutex;
  // Bands write disjoint rows. This repeats decode_source's steps for straight, sRGB input.
  const auto work = [&] {
    try {
      std::vector<float> row(std::size_t(width) * 4);
      std::vector<color::Pixel> pixels(width);
      for (auto band = next++; band < bands && !failed && !stop.stop_requested(); band = next++) {
        const auto end = std::min(height, (band + 1) * band_rows);
        for (auto y = band * band_rows; y < end; ++y) {
          // The conversion OIIO applies when it reads 8-bit samples as float.
          OIIO::convert_pixel_values(OIIO::TypeDesc::UINT8, rgba.data() + y * stride, OIIO::TypeDesc::FLOAT,
                                     row.data(), int(width) * 4);
          for (std::size_t x = 0; x < width; ++x)
            pixels[x] = {row[x * 4], row[x * 4 + 1], row[x * 4 + 2], alpha ? row[x * 4 + 3] : 1.0F};
          conversion.apply(pixels);
          for (std::size_t x = 0; x < width; ++x) {
            auto pixel = pixels[x];
            for (int c = 0; c < 3; ++c) pixel[c] *= pixel[3];
            if (pixel[3] == 0) pixel = {};
            result.half_pixels[std::size_t(y) * width + x] = {core::float_to_half(pixel[0]), core::float_to_half(pixel[1]),
                core::float_to_half(pixel[2]), core::float_to_half(pixel[3])};
          }
        }
      }
    } catch (...) {
      std::lock_guard lock(error_mutex);
      if (!error) error = std::current_exception();
      failed = true;
    }
  };
  {
    std::vector<std::jthread> threads;
    threads.reserve(workers - 1);
    for (std::size_t n = 1; n < workers; ++n) threads.emplace_back(work);
    work();
  }
  if (error) std::rethrow_exception(error);
  detail::cancelled(stop);
  return result;
}
}  // namespace vecto::image_io
