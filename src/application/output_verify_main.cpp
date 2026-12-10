#include "../image_io/stream_output_internal.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
int verify(int argc,const std::filesystem::path& source,const std::wstring& width_text,
    const std::wstring& height_text,const std::wstring& mode_text,const std::wstring& compression,
    const std::wstring& compression_level,const std::filesystem::path& result) {
  if(argc!=8) return 2;
  try {
    const auto width=std::stoul(width_text),height=std::stoul(height_text);
    if(!width || !height || width>16384 || height>16384) throw std::runtime_error("Invalid verification dimensions");
    vecto::image_io::FileOutputOptions options;
    auto mode=mode_text;
    if(const auto split=mode.find(L':');split!=std::wstring::npos) {
      const auto name=std::filesystem::path(mode.substr(split+1)).string();
      if(name.starts_with("icc-")) {
        // Custom destination: only the required embedded identity crosses the process boundary.
        auto identity=std::make_shared<vecto::core::IccProfileResource>();
        identity->sha256=name.substr(4);
        if(!vecto::core::valid_icc_digest(identity->sha256)) throw std::runtime_error("Invalid verification ICC identity");
        options.profile=vecto::core::OutputColorProfile(vecto::core::IccProfileRef{std::move(identity)});
      } else {
        const auto profile=vecto::core::parse_color_profile(name);
        if(!profile || *profile==vecto::core::ColorProfile::srgb) throw std::runtime_error("Invalid verification profile");
        options.profile=*profile;
      }
      mode.resize(split);
      if(mode!=L"png" && mode!=L"png16" && mode!=L"jpg" && mode!=L"tiff" && mode!=L"tiff-cmyk8" && mode!=L"tiff-cmyk16")
        throw std::runtime_error("Profile applies only to PNG/JPEG/TIFF verification");
    }
    if((mode==L"tiff-cmyk8" || mode==L"tiff-cmyk16") && !options.profile.custom())
      throw std::runtime_error("CMYK TIFF verification requires its ICC identity");
    if(mode==L"png" || mode==L"png16") {
      options.format=vecto::image_io::FileOutputFormat::png;
      options.bit_depth=mode==L"png16"?16:8;
      options.png_compression_level=std::stoi(compression);
    } else if(mode==L"jpg") options.format=vecto::image_io::FileOutputFormat::jpeg;
    else if(mode==L"tiff") options.format=vecto::image_io::FileOutputFormat::tiff;
    else if(mode==L"tiff-cmyk8" || mode==L"tiff-cmyk16") {
      options.format=vecto::image_io::FileOutputFormat::tiff; options.cmyk=true;
      options.bit_depth=mode==L"tiff-cmyk16"?16:8;
    }
    else if(mode==L"exr-half" || mode==L"exr-float") {
      options.format=vecto::image_io::FileOutputFormat::exr; options.full_float=mode==L"exr-float";
      if(compression==L"none") options.exr_compression=vecto::image_io::ExrCompression::none;
      else if(compression==L"rle") options.exr_compression=vecto::image_io::ExrCompression::rle;
      else if(compression==L"zip") options.exr_compression=vecto::image_io::ExrCompression::zip;
      else if(compression==L"zips") options.exr_compression=vecto::image_io::ExrCompression::zips;
      else if(compression==L"piz") options.exr_compression=vecto::image_io::ExrCompression::piz;
      else if(compression==L"pxr24") options.exr_compression=vecto::image_io::ExrCompression::pxr24;
      else if(compression==L"b44") options.exr_compression=vecto::image_io::ExrCompression::b44;
      else if(compression==L"b44a") options.exr_compression=vecto::image_io::ExrCompression::b44a;
      else if(compression==L"dwaa") options.exr_compression=vecto::image_io::ExrCompression::dwaa;
      else if(compression==L"dwab") options.exr_compression=vecto::image_io::ExrCompression::dwab;
      else throw std::runtime_error("Invalid EXR verification compression");
      options.exr_dwa_compression_level=std::stof(compression_level);
    } else throw std::runtime_error("Invalid verification format");
    const auto preview=vecto::image_io::verify_output_file(source,std::uint32_t(width),std::uint32_t(height),options);
    const std::array<std::uint32_t,6> header{0x31564f56,1,preview.metadata.width,preview.metadata.height,
        std::uint32_t(width),std::uint32_t(height)};
    std::ofstream file(result,std::ios::binary|std::ios::trunc);
    file.write(reinterpret_cast<const char*>(header.data()),sizeof(header));
    file.write(reinterpret_cast<const char*>(preview.pixels.data()),std::streamsize(preview.pixels.size()*sizeof(vecto::color::Pixel)));
    file.close();
    if(!file) throw std::runtime_error("Could not write bounded output inspection result");
    return 0;
  } catch(const std::exception& error) {
    std::ofstream message(std::filesystem::path(result.wstring()+L".error"),std::ios::binary|std::ios::trunc);
    const std::string text=error.what(); message.write(text.data(),std::streamsize(std::min<std::size_t>(text.size(),4096)));
    std::cerr<<error.what()<<'\n'; return 1;
  }
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
  if(argc!=8) return 2;
  return verify(argc,argv[1],argv[2],argv[3],argv[4],argv[5],argv[6],argv[7]);
}
#else
int main(int argc,char** argv) {
  if(argc!=8) return 2;
  return verify(argc,argv[1],std::filesystem::path(argv[2]).wstring(),std::filesystem::path(argv[3]).wstring(),
      std::filesystem::path(argv[4]).wstring(),std::filesystem::path(argv[5]).wstring(),
      std::filesystem::path(argv[6]).wstring(),argv[7]);
}
#endif
