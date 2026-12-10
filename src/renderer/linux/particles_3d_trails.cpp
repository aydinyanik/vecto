#include "particles_3d_trails.hpp"
#include "particles_3d_kaleidoscope.hpp"
#include <algorithm>
#include <bit>
namespace vecto::renderer::particles3d {
namespace {
std::uint32_t word(float value) {return std::bit_cast<std::uint32_t>(value);}
}
std::uint32_t write_trail_sections(const core::Particle3DFrame& frame,std::vector<std::uint32_t>& table,
    std::size_t table_begin,std::size_t window) {
  const auto groups=std::uint32_t(frame.groups.size());
  const auto render=table.size();
  table.insert(table.end(),{std::uint32_t(frame.trails.size()),groups,0U,0U});
  std::uint32_t row=1;
  for(const auto& trail:frame.trails) {
    float peak=0;
    for(const auto& sample:trail.along)peak=std::max({peak,sample.color[0],sample.color[1],sample.color[2]});
    table.insert(table.end(),{row,trail.ring,trail.points,word(float(trail.length)),word(float(trail.width)),word(float(trail.opacity)),
        word(float(trail.intensity)),std::uint32_t(trail.blend),std::uint32_t(trail.color),trail.populations.empty()?0U:1U,
        word(peak*float(trail.intensity)),0U,0U,0U,0U,0U});
    for(std::uint32_t group=0;group<groups;++group)
      table.push_back(word(trail.populations.empty() || group>=trail.populations.size()?1.f:trail.populations[group]));
    for(const auto& sample:trail.along)
      for(float value:{sample.width,sample.opacity,sample.color[0],sample.color[1],sample.color[2],sample.color[3]})table.push_back(word(value));
    row+=3+4*trail.ring;
  }
  const auto recording=std::uint32_t(table.size());
  table.push_back(std::uint32_t(frame.trails.size()));row=1;
  for(const auto& trail:frame.trails) {
    const auto entries=trail.ticks.size()==1?std::size_t{1}:std::max<std::size_t>(window,1);
    table.insert(table.end(),{row,trail.ring,std::uint32_t(entries),std::uint32_t(trail.populations.size())});
    for(float value:trail.populations)table.push_back(word(value));
    for(std::size_t entry=0;entry<entries;++entry) {
      const auto& tick=trail.at(table_begin+entry);
      table.insert(table.end(),{word(tick.length),word(tick.interval),tick.points});
    }
    row+=3+4*trail.ring;
  }
  table[render+2]=std::uint32_t(table.size());
  table.insert(table.end(),{std::uint32_t(frame.connects.size()),groups,connect_slots(frame),0U});
  std::uint32_t slot=0;
  for(const auto& connect:frame.connects) {
    table.insert(table.end(),{connect.maximum,word(float(connect.distance)),word(float(connect.min_distance)),word(float(connect.width)),
        word(float(connect.opacity)),word(float(connect.intensity)),std::uint32_t(connect.blend),std::uint32_t(connect.color_mode),
        word(connect.color[0]),word(connect.color[1]),word(connect.color[2]),word(connect.color[3]),connect.fade?1U:0U,
        word(float(connect.fade_start)),connect.populations.empty()?0U:1U,slot});
    for(std::uint32_t group=0;group<groups;++group)
      table.push_back(word(connect.populations.empty() || group>=connect.populations.size()?1.f:connect.populations[group]));
    slot+=connect.maximum;
  }
  // Word 3 of the render section: the Kaleidoscope section (8.10), 0 without copies.
  table[render+3]=append_kaleidoscope_section(frame,table);
  return recording;
}
std::uint32_t connect_slots(const core::Particle3DFrame& frame) {
  std::uint32_t slots{};
  for(const auto& connect:frame.connects)slots+=connect.maximum;
  return slots;
}
bool trail_sample_row(const core::Particle3DFrame& frame,std::uint32_t row) {
  std::uint32_t first=1;
  for(const auto& trail:frame.trails) {
    const auto samples=first+3,end=samples+4*trail.ring;
    if(row>=samples && row<end)return (row-samples)%4==0;
    first=end;
  }
  return false;
}
std::uint64_t trail_pair_estimate(const core::Particle3DFrame& frame,std::uint32_t sources) {
  // A few tiles per drawn segment; the renderer reports the exact demand after a frame.
  std::uint64_t segments{};
  for(const auto& trail:frame.trails)segments+=std::min<std::uint32_t>(trail.points,254);
  // A line is drawn from one of its two ends: about half the slots of each particle.
  segments+=(connect_slots(frame)+1)/2;
  return std::min<std::uint64_t>(std::uint64_t(sources)*std::min<std::uint64_t>(segments,254)*4,std::uint64_t(1)<<24);
}
}
