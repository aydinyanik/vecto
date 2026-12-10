#pragma once
#include "vecto/core/brush_velocity.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include <chrono>
#include <cmath>

class QTabletEvent;

namespace vecto::ui::windows {
// `speed` follows one stroke: a call without `previous` starts it again, later calls pass
// the stroke's previous sample.
geometry::PencilSample capture_brush_input(core::BrushVelocity& speed,core::Point point,double pressure,bool available,
    core::Point tilt={},double roll=0,const geometry::PencilSample* previous=nullptr);
// Barrel roll (Apple Pencil Pro, Art Pen) as [-1, 1) of a half turn; 0 when the pen has none.
double tablet_roll(const QTabletEvent& event);
// Monotonic seconds, the time base of captured pen samples.
double steady_seconds();
}
