// Compiled, bounded integral lookup. The audio callback never allocates or
// evaluates a document; sub-cell integration preserves continuously keyed speed.
struct AudioCompositionTime {
  const GroupIntent* placement{};
  const ArtboardIntent* source{};
  double fps{24}, begin{}, step{};
  std::vector<double> integral;
  std::array<const AnimationTrack*, kCompositionNumbers.size()> numbers{};
  const AnimationTrack* mode{};
  double speed(double seconds) const noexcept {
    return std::clamp(sampled(numbers[3], seconds * fps, placement->composition->speed), .001, 1000.);
  }
  double area(double a, double b) const noexcept {
    if (b<a) return -area(b,a);
    const auto smooth=[&](double left,double right){return (right-left)*
        (speed(std::nextafter(left,right))+4*speed((left+right)*.5)+speed(std::nextafter(right,left)))/6;};
    double value{};
    if (numbers[3]) {
      const auto& keys=numbers[3]->keys;
      auto key=std::upper_bound(keys.begin(),keys.end(),a*fps,[](double frame,const auto& k){return frame<k.frame;});
      for(;key!=keys.end()&&key->frame<b*fps;++key) {
        const auto split=key->frame/fps;
        if(split>a&&split<b){value+=smooth(a,split);a=split;}
      }
    }
    return value+smooth(a,b);
  }
  double primitive(double seconds) const noexcept {
    if (integral.empty()) return seconds * placement->composition->speed;
    const auto index = std::clamp(std::floor((seconds-begin)/step), 0., double(integral.size()-1));
    const auto start = begin + index*step;
    return integral[std::size_t(index)] + area(start,seconds);
  }
  std::optional<double> map(double parent) const noexcept {
    ArtboardCompositionIntent c; // Do not copy the source UUID string on the audio thread.
    const auto& authored = *placement->composition; c.playback = authored.playback;
    for (std::size_t i=0;i<numbers.size();++i) {
      const auto& property = kCompositionNumbers[i];
      c.*property.member = std::clamp(sampled(numbers[i], parent*fps, authored.*property.member), property.low, property.high);
    }
    if (mode) if (const auto value = sample_track(*mode,parent*fps)) if (const auto* name = std::get_if<std::string>(&*value))
      for (std::size_t i=0;i<kCompositionPlaybackNames.size();++i) if (*name==kCompositionPlaybackNames[i]) c.playback=static_cast<CompositionPlayback>(i);
    // Video frame-rate preservation holds pictures, never quantizes the audio clock.
    c.preserve_frame_rate = false;
    if (c.playback == CompositionPlayback::hold_frame) return {}; // A still frame has no advancing audio.
    const auto elapsed = integral.empty() ? (parent-c.in_seconds)*c.speed : primitive(parent)-primitive(c.in_seconds);
    const auto raw = c.source_offset_seconds + elapsed;
    if (c.playback == CompositionPlayback::hold_ends && (raw < source->timeline.playback_start/source->timeline.fps ||
        raw >= (double(source->timeline.playback_end)+1)/source->timeline.fps)) return {};
    return composition_source_seconds(c,parent,source->timeline.playback_start,source->timeline.playback_end,source->timeline.fps,elapsed);
  }
};
std::shared_ptr<const AudioCompositionTime> compile_audio_time(const Document& document, const GroupIntent& group,
    std::size_t& bytes, std::stop_token stop) {
  auto result=std::make_shared<AudioCompositionTime>(); result->placement=&group;
  result->source=document.find_artboard(group.composition->source);
  const auto* board=document.owning_artboard(group.id);
  if(!board||!result->source)throw std::runtime_error("Nested audio source artboard is missing");
  result->fps=board->timeline.fps;
  for(std::size_t i=0;i<result->numbers.size();++i)result->numbers[i]=enabled_track(document,group.id,kCompositionNumbers[i].id);
  result->mode=enabled_track(document,group.id,"composition.playback");
  if(result->numbers[3]) {
    auto first=std::min(group.composition->in_seconds,board->timeline.playback_start/result->fps);
    auto last=std::max(group.composition->in_seconds,(double(board->timeline.playback_end)+1)/result->fps);
    if(result->numbers[0])for(const auto& key:result->numbers[0]->keys)if(const auto* value=std::get_if<double>(&key.value)){first=std::min(first,*value);last=std::max(last,*value);}
    result->step=1/(result->fps*64); result->begin=std::floor(first/result->step)*result->step;
    const auto size=std::ceil((last-result->begin)/result->step)+1;
    if(!std::isfinite(size)||size>1048576||bytes+std::size_t(size)*sizeof(double)>64u*1024u*1024u)
      throw std::runtime_error("Animated composition audio exceeds its 64 MiB time-map budget");
    result->integral.resize(std::size_t(size));bytes+=result->integral.size()*sizeof(double);
    for(std::size_t i=1;i<result->integral.size();++i){if((i&4095)==0&&stop.stop_requested())throw std::runtime_error("Cancelled");
      const auto a=result->begin+(i-1)*result->step;result->integral[i]=result->integral[i-1]+result->area(a,a+result->step);}
  }
  return result;
}
