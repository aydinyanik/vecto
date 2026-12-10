#include "vecto/application/output.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vecto::application {
OutputPublication::OutputPublication(std::filesystem::path destination, std::uint64_t required_space, bool replace)
    : destination_(std::filesystem::absolute(std::move(destination))), replace_(replace) {
  if(destination_.filename().empty()) throw std::runtime_error("Output filename must not be empty");
  const auto parent=destination_.parent_path();
  if(std::filesystem::exists(destination_)) {
    if(!replace_) throw std::runtime_error("Output already exists; choose a new filename");
    if(!std::filesystem::is_regular_file(destination_))
      throw std::runtime_error("Output destination is not a regular file and cannot be overwritten");
  }
  if(std::filesystem::space(parent).available<required_space)
    throw std::runtime_error("Insufficient disk space for output staging");
  directory_=parent/(".vecto-output-"+core::make_uuid_v7().text());
  file_=directory_/("output"+destination_.extension().string());
  if(!std::filesystem::create_directory(directory_))
    throw std::runtime_error("Could not create private output staging");
}
OutputPublication::~OutputPublication() {
  std::error_code error; std::filesystem::remove_all(directory_,error);
}
void OutputPublication::commit(std::stop_token stop) {
  if(stop.stop_requested()) throw std::runtime_error("Render cancelled");
  if(published_) throw std::runtime_error("Output was already published");
  if(!std::filesystem::is_regular_file(file_) || !std::filesystem::file_size(file_))
    throw std::runtime_error("Output staging is empty or unavailable");
  if(replace_) {
    // Same-directory rename replaces the destination atomically.
#ifdef _WIN32
    if(!MoveFileExW(file_.c_str(),destination_.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
      throw std::runtime_error("Output could not overwrite the existing file (in use or permission denied)");
#else
    std::error_code error;
    std::filesystem::rename(file_,destination_,error);
    if(error) throw std::runtime_error("Output could not overwrite the existing file: "+error.message());
#endif
    published_=true;
    return;
  }
  std::error_code error;
  std::filesystem::create_hard_link(file_,destination_,error);
  if(error) throw std::runtime_error("Output publication failed (existing name, permission or unsupported filesystem): "+error.message());
  published_=true; // Publication wins concurrent cancellation; never delete the destination.
}
void publish_output(const std::filesystem::path& destination,
                    std::span<const std::uint8_t> bytes, std::stop_token stop, bool replace) {
  const auto cancelled = [&] {
    if (stop.stop_requested()) throw std::runtime_error("Render cancelled");
  };
  cancelled();
  if (bytes.empty() || destination.filename().empty())
    throw std::runtime_error("Output bytes and filename must not be empty");
  OutputPublication publication(destination,bytes.size(),replace);
  std::ofstream file(publication.file(), std::ios::binary | std::ios::trunc);
  if (!file) throw std::runtime_error("Could not open output staging file");
  for (std::size_t offset = 0; offset < bytes.size();) {
    cancelled();
    const auto count = std::min<std::size_t>(1024 * 1024, bytes.size() - offset);
    file.write(reinterpret_cast<const char*>(bytes.data() + offset), static_cast<std::streamsize>(count));
    if (!file) throw std::runtime_error("Output write failed; destination preserved");
    offset += count;
  }
  file.close();
  if (!file) throw std::runtime_error("Output close failed; destination preserved");
  publication.commit(stop);
}
} // namespace vecto::application
