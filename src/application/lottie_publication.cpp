// LOTTIE-007: all-or-nothing publication of a Lottie JSON and its sidecar images,
// reusing the atomic no-clobber OutputPublication staging.
#include "vecto/application/lottie_export.hpp"
#include <fstream>
#include <stdexcept>

namespace vecto::application {
namespace {
void write(const std::filesystem::path& path,std::span<const char> bytes,std::stop_token stop) {
  std::ofstream output(path,std::ios::binary|std::ios::trunc);
  for(std::size_t offset=0;offset<bytes.size();offset+=65536) {
    if(stop.stop_requested())throw std::runtime_error("Lottie file writing canceled");
    output.write(bytes.data()+offset,static_cast<std::streamsize>(std::min<std::size_t>(65536,bytes.size()-offset)));
  }
  output.flush();if(!output)throw std::runtime_error("Could not write Lottie temporary output");
}
bool same_file(const std::filesystem::path& path,const std::vector<std::uint8_t>& bytes) {
  std::error_code error;
  if(!std::filesystem::is_regular_file(path,error) || std::filesystem::file_size(path,error)!=bytes.size())return false;
  std::ifstream input(path,std::ios::binary);std::vector<char> existing(bytes.size());
  input.read(existing.data(),static_cast<std::streamsize>(existing.size()));
  return input && std::equal(existing.begin(),existing.end(),bytes.begin(),[](char a,std::uint8_t b){return std::uint8_t(a)==b;});
}
}
struct LottiePublication::Impl {
  std::filesystem::path json_path;
  std::unique_ptr<OutputPublication> json;
  struct Sidecar { std::filesystem::path destination; std::unique_ptr<OutputPublication> staged; };
  std::vector<Sidecar> sidecars;
  std::vector<std::filesystem::path> created_directories;
  bool committed{};
  ~Impl() {
    // Each OutputPublication removes its own staging first; folders this
    // publication created are removed again unless it was committed.
    sidecars.clear();json.reset();
    if(committed)return;
    std::error_code error;
    for(auto it=created_directories.rbegin();it!=created_directories.rend();++it)std::filesystem::remove(*it,error);
  }
};
LottiePublication::LottiePublication(std::filesystem::path path,std::string_view bytes,
    const std::vector<LottieAsset>& assets,std::stop_token stop):impl_(std::make_unique<Impl>()) {
  auto& s=*impl_;s.json_path=std::filesystem::absolute(path);
  std::uint64_t total=bytes.size();for(const auto& asset:assets)total+=asset.png.size();
  s.json=std::make_unique<OutputPublication>(s.json_path,total);
  write(s.json->file(),{bytes.data(),bytes.size()},stop);
  const auto folder=s.json_path.parent_path();
  for(const auto& asset:assets) {
    const auto relative=std::filesystem::path(asset.path).lexically_normal();
    if(asset.png.empty() || relative.is_absolute() || relative.empty() || *relative.begin()==".." || relative.filename().extension()!=".png")
      throw std::runtime_error("Invalid Lottie sidecar asset path: "+asset.path);
    const auto destination=folder/relative;
    if(std::ranges::any_of(s.sidecars,[&](const auto& other){return other.destination==destination;}))continue;
    if(std::filesystem::exists(destination)) {
      // Content-named: an identical file is reused, a different one is never overwritten.
      if(!same_file(destination,asset.png))throw std::runtime_error("A different file already exists at "+destination.string()+"; choose another folder.");
      continue;
    }
    // OutputPublication stages beside its destination, so its folder must exist
    // first. Folders created here are removed again unless publication succeeds.
    for(auto parent=destination.parent_path();!std::filesystem::exists(parent);parent=parent.parent_path())
      s.created_directories.insert(s.created_directories.begin(),parent);
    for(const auto& directory:s.created_directories)std::filesystem::create_directory(directory);
    auto staged=std::make_unique<OutputPublication>(destination,asset.png.size());
    write(staged->file(),{reinterpret_cast<const char*>(asset.png.data()),asset.png.size()},stop);
    s.sidecars.push_back({destination,std::move(staged)});
  }
}
LottiePublication::~LottiePublication()=default;
void LottiePublication::commit(std::stop_token stop) {
  auto& s=*impl_;
  if(s.committed)throw std::runtime_error("Lottie output was already published");
  std::vector<std::filesystem::path> published;
  try {
    for(auto& sidecar:s.sidecars) {sidecar.staged->commit(stop);published.push_back(sidecar.destination);}
    // The JSON entry point is last: until it exists no partial export is visible.
    s.json->commit(stop);
  } catch(...) {
    std::error_code error;for(const auto& path:published)std::filesystem::remove(path,error);
    throw;
  }
  s.committed=true;
}
} // namespace vecto::application
