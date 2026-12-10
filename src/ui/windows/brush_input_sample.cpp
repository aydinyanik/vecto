#include "brush_input_sample.hpp"
#include <QtGui/QTabletEvent>

namespace vecto::ui::windows {

geometry::PencilSample capture_brush_input(core::BrushVelocity& speed,core::Point point,double pressure,bool available,
    core::Point tilt,double roll,const geometry::PencilSample* previous) {
  geometry::PencilSample sample{point,pressure,available,tilt.x,tilt.y};
  sample.roll=roll;
  sample.timestamp=steady_seconds();
  // Speed between two samples swings with their arrival times; the stroke's measurement does not.
  if(!previous)speed={};
  const double travel=previous ? std::hypot(point.x-previous->position.x,point.y-previous->position.y):0.;
  speed.sample(travel,sample.timestamp);
  sample.velocity=speed.advance(travel);
  return sample;
}

double tablet_roll(const QTabletEvent& event) {
  const double turns=event.rotation()/180.;
  if(!std::isfinite(turns))return 0;
  return turns-2*std::floor((turns+1)/2);
}

double steady_seconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace vecto::ui::windows
