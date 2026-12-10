#include "constraint_kind_presentation.hpp"

namespace vecto::ui::windows {

QStringView constraint_kind_icon(core::ObjectConstraintKind kind) noexcept {
  using enum core::ObjectConstraintKind;
  switch (kind) {
    case parent: return u"link";
    case ik_chain: return u"bone";
    case aim: return u"crosshair";
    case limit: return u"square-dashed";
    case distance: return u"move-horizontal";
    case path_follow: return u"spline";
    case attach: return u"pin";
    case spring: return u"activity";
    case delay: return u"history";
    case spring_chain: return u"waves";
    case poses: return u"user-round";
    case track: return u"focus";
    case stabilize: return u"scan";
    case landmark: return u"waypoints";
    default: return u"move";
  }
}

QString constraint_kind_tooltip(core::ObjectConstraintKind kind) {
  using enum core::ObjectConstraintKind;
  switch (kind) {
    case parent: return QStringLiteral("Make each selected object follow a picked object as if parented, without reparenting it");
    case ik_chain: return QStringLiteral("Add an IK Chain tag from the selected root Bone to an end Bone below it");
    case aim: return QStringLiteral("Turn each selected object so an axis points at a picked object");
    case limit: return QStringLiteral("Keep each selected object's position, rotation or scale between a minimum and a maximum");
    case distance: return QStringLiteral("Keep each selected object at, or within, a distance from a picked object");
    case path_follow: return QStringLiteral("Move each selected object along a picked curve by an animatable position");
    case attach: return QStringLiteral("Pin each selected object to the nearest point of a picked curve, or to a Point Selection");
    case spring: return QStringLiteral("Let each selected object overshoot and settle behind its own motion");
    case delay: return QStringLiteral("Make each selected object repeat its own motion a moment later");
    case spring_chain: return QStringLiteral("Let a tail or strand of Bones from the selected root Bone swing, whip and hang behind its motion");
    case track: return QStringLiteral("Make each selected object follow tracked footage features: pick a marker; two or more tracks also turn and scale it");
    case stabilize: return QStringLiteral("Hold tracked footage steady: the plate moves against its tracks' motion so the feature stays where it is on the Reference Frame (select a video)");
    case landmark: return QStringLiteral("Place each selected 3D object on a landmark of a camera solve, in its aligned scene: pick a marker or a point cloud landmark");
    case poses: return QStringLiteral("Store poses of the selected rig root's hierarchy and blend them with keyable weights, for faces, hands and driven poses");
    default: return QStringLiteral("Make each selected object copy the position, rotation and scale of a picked object");
  }
}

}  // namespace vecto::ui::windows
