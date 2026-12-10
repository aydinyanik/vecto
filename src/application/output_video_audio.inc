std::uint64_t write_audio(const std::filesystem::path& path, const OutputVideoAudio& audio,
                         double duration, std::stop_token stop) {
  if (!audio.mix->complete()) throw std::runtime_error("Editorial audio is still decoding or unresolved; wait for decoding or relink before export");
  const auto count=std::ceil(duration*48000.-1e-8);
  if (!std::isfinite(count) || count<1 || count>double(INT64_MAX/8)-128 || !std::isfinite(audio.start_seconds))
    throw std::runtime_error("Editorial audio exceeds the WAV staging duration limit");
  const auto frames=std::uint64_t(count), bytes=frames*8;
  if (std::filesystem::space(path.parent_path()).available < bytes+16u*1024u*1024u)
    throw std::runtime_error("Not enough space for editorial PCM staging");
  std::ofstream output(path,std::ios::binary|std::ios::trunc);
  const auto word=[&](std::uint64_t value,unsigned size) {
    for(unsigned i=0;i<size;++i) output.put(static_cast<char>((value>>(8*i))&255));
  };
  const bool large = bytes + 50 > UINT32_MAX;
  output.write(large ? "RF64" : "RIFF",4); word(large ? UINT32_MAX : bytes+50,4); output.write("WAVE",4);
  if (large) {
    output.write("ds64",4); word(28,4); word(bytes+86,8); word(bytes,8); word(frames,8); word(0,4);
  }
  output.write("fmt ",4); word(18,4);
  word(3,2); word(2,2); word(48000,4); word(48000*8,4); word(8,2); word(32,2); word(0,2);
  output.write("fact",4); word(4,4); word(std::min<std::uint64_t>(frames,UINT32_MAX),4);
  output.write("data",4); word(large ? UINT32_MAX : bytes,4);
  std::array<float,4096*2> samples{};
  std::array<char,4096*8> packed{};
  core::AudioStreamCache stream_cache;
  for(std::uint64_t first=0;first<frames;) {
    if(stop.stop_requested()) throw std::runtime_error("Editorial audio render cancelled");
    const auto size=std::size_t(std::min<std::uint64_t>(4096,frames-first));
    audio.mix->render(audio.start_seconds+double(first)/48000.,std::span(samples).first(size*2),48000,stream_cache,stop);
    for(std::size_t i=0;i<size*2;++i) {
      const auto bits=std::bit_cast<std::uint32_t>(samples[i]);
      for(unsigned byte=0;byte<4;++byte) packed[i*4+byte]=static_cast<char>((bits>>(byte*8))&255);
    }
    output.write(packed.data(),static_cast<std::streamsize>(size*8)); first+=size;
    if(!output) throw std::runtime_error("Cannot stage editorial audio PCM");
  }
  output.close(); if(!output) throw std::runtime_error("Cannot finish editorial audio PCM");
  return frames;
}
void verify_audio(const std::filesystem::path& file,std::uint64_t frames,std::string_view codec,const std::string& executable,std::stop_token stop) {
  const auto probe=file.parent_path()/"audio-probe.txt";
  OutputVideoProcess inspect(executable,{"-v","error","-select_streams","a:0","-show_entries",
      "stream=codec_name,sample_rate,channels,start_time,duration","-of","default=noprint_wrappers=1",video_path(file)},probe,stop);
  inspect.finish(); std::map<std::string,std::string> fields;
  std::istringstream lines(video_process_text(probe));
  for(std::string line;std::getline(lines,line);) {
    if(!line.empty() && line.back()=='\r') line.pop_back();
    if(const auto equal=line.find('=');equal!=std::string::npos) fields[line.substr(0,equal)]=line.substr(equal+1);
  }
  const auto number=[&](const char* field) {
    std::istringstream value(fields[field]); value.imbue(std::locale::classic()); double result{};
    if(!(value>>result) || !std::isfinite(result)) throw std::runtime_error("Audio verification metadata is incomplete");
    return result;
  };
  if(fields["codec_name"]!=codec || number("sample_rate")!=48000 || number("channels")!=2 ||
      std::abs(number("start_time"))>1./48000 || std::abs(number("duration")-double(frames)/48000)>1.1/48000)
    throw std::runtime_error("Audio verification failed: expected zero-origin 48 kHz stereo "+std::string(codec)+" with the rendered duration");
}
