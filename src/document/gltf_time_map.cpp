#include "vecto/core/gltf_time_map.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/speed_integral.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace vecto::core {
double gltf_source_time(const Document& document,const ImageIntent& image,double timeline_seconds) {
  if(!image.gltf || !std::isfinite(timeline_seconds))throw std::invalid_argument("Invalid glTF time request");
  const auto& settings=*image.gltf;
  double begin=settings.trim_start,end=std::max(begin,settings.trim_end);
  if(image.gltf_source && settings.clip>=0 && std::size_t(settings.clip)<image.gltf_source->clips.size()) {
    const auto& clip=image.gltf_source->clips[std::size_t(settings.clip)];
    begin=std::clamp(begin,clip.start,clip.end);end=std::clamp(end,begin,clip.end);
  }
  double source=settings.source_time;
  if(!settings.remap) {
    double elapsed=(timeline_seconds-settings.timeline_offset)*settings.speed/100;
    const auto* track=document.find_raw_only_animation_track(image.id,"gltf.speed");
    if(track && track->enabled && !track->keys.empty()) {
      const auto* board=document.owning_artboard(image.id);
      const double fps=board?document.timeline(board->id).fps:document.timeline().fps;
      const auto* original=document.raster.find_image(image.id);
      const double base=original && original->gltf?original->gltf->speed:settings.speed;
      elapsed=speed_track_integral(*track,settings.timeline_offset*fps,timeline_seconds*fps,base,-100000,100000)/(100*fps);
    }
    source=begin+settings.source_offset+elapsed;
  }
  if(!std::isfinite(source))throw std::runtime_error("glTF time mapping exceeded the bounded integration budget");
  if(settings.loop && end>begin) {
    double offset=std::fmod(source-begin,end-begin);if(offset<0)offset+=end-begin;
    return begin+offset;
  }
  return std::clamp(source,begin,end);
}
}
