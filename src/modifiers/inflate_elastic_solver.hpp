#pragma once
#include "inflate_contact.hpp"
#include "vecto/core/specialized_deformer_intents.hpp"
#include "inflate_elastic_response.hpp"
#include <limits>
#include <memory>

namespace vecto::core::inflate_detail {
struct Skin {
  std::vector<Point> rest, target, normals, neutral, clearance_normals;
  std::vector<double> drive, parameters, inward_limit, outward_limit, gradient_norm;
  std::vector<std::array<double,2>> clearance;
  std::vector<bool> clearance_active;
  std::vector<std::size_t> sources;
  std::shared_ptr<const ElasticResponse> elastic;
  std::size_t first{}, end{}, contour{}, chamber{};
  double area{}, perimeter{}, polarity{}, radius{}, width{}, neutral_area{};
};

struct SkinReference {
  SkinOverlapMask overlaps;
  bool valid{};
};

inline void prepare_skin_clearance(std::vector<Skin>&, const SkinOverlapMask&);

inline bool contains(const std::vector<Point>& polygon, Point p) {
  bool inside = false;
  for (std::size_t i = 0, j = polygon.size()-1; i < polygon.size(); j = i++) {
    const auto a = polygon[j], b = polygon[i];
    if ((a.y > p.y) != (b.y > p.y) && p.x < a.x+(p.y-a.y)*(b.x-a.x)/(b.y-a.y)) inside = !inside;
  }
  return inside;
}

inline SkinReference prepare_skins(std::vector<Skin>& skins, FillRule fill, double tension) {
  std::vector<std::vector<Point>> source;
  for (const auto& skin : skins) source.push_back(skin.rest);
  SkinReference reference{SkinOverlapMask(skins.size(),std::vector<bool>(skins.size())),false};
  reference.valid = simple_skins(source,{},&reference.overlaps);
  const auto& overlaps = reference.overlaps;
  std::vector<std::array<double,4>> bounds;
  for (const auto& skin : skins) {
    const auto p = skin.rest.front();
    std::array<double,4> b{p.x,p.y,p.x,p.y};
    for (const auto q : skin.rest) {
      b[0] = std::min(b[0],q.x); b[1] = std::min(b[1],q.y);
      b[2] = std::max(b[2],q.x); b[3] = std::max(b[3],q.y);
    }
    bounds.push_back(b);
  }
  // Counters belong to their surrounding chamber, not to separate balloons.
  std::vector<std::size_t> parent(skins.size(), skins.size());
  for (std::size_t c = 0; c < skins.size(); ++c)
    for (std::size_t d = 0; d < skins.size(); ++d)
      if (std::abs(skins[d].area) > std::abs(skins[c].area) &&
          (parent[c] == skins.size() || std::abs(skins[d].area) < std::abs(skins[parent[c]].area)) &&
          contains(skins[d].rest, skins[c].rest.front()) &&
          std::ranges::all_of(skins[c].rest,[&](Point p) { return contains(skins[d].rest,p); })) parent[c] = d;
  for (std::size_t c = 0; c < skins.size(); ++c) {
    auto& skin = skins[c];
    int winding = 0; std::size_t depth = 0;
    for (auto p = parent[c]; p != skins.size(); p = parent[p]) {
      ++depth; winding += skins[p].area > 0 ? 1 : -1;
    }
    const int orientation = skin.area > 0 ? 1 : -1;
    const bool outside = fill == FillRule::even_odd ? depth%2 != 0 : winding != 0;
    const bool inside = fill == FillRule::even_odd ? !outside : winding+orientation != 0;
    skin.polarity = outside == inside ? 0 : orientation*(inside ? 1.0 : -1.0);
    skin.chamber = c;
    if (outside && !inside) skin.chamber = parent[c];
  }
  for (auto& skin : skins) {
    const auto n = skin.rest.size();
    skin.target.resize(n);
    std::vector<double> widths;
    skin.inward_limit.resize(n); skin.outward_limit.resize(n); skin.normals.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
      const auto tangent = sub(skin.rest[(i+1)%n],skin.rest[(i+n-1)%n]);
      const double length = std::hypot(tangent.x,tangent.y);
      const Point normal = length > 1e-12 ? Point{skin.polarity*tangent.y/length,-skin.polarity*tangent.x/length} : Point{};
      skin.normals[i] = normal;
      double inward = std::numeric_limits<double>::infinity(), outward = inward;
      // Limit pressure against the opposite skin, including counters. This
      // changes stroke thickness, rather than applying a transform to a glyph.
      for (std::size_t offset = 0; offset < skins.size(); ++offset) {
        const auto c = (std::size_t(&skin-skins.data())+offset)%skins.size();
        if (overlaps[std::size_t(&skin-skins.data())][c]) continue;
        const auto& other = skins[c];
        double entry = -inward, exit = outward;
        const double origin[]{skin.rest[i].x,skin.rest[i].y}, direction[]{normal.x,normal.y};
        for (int axis = 0; axis < 2; ++axis) {
          if (std::abs(direction[axis]) < 1e-12) {
            if (origin[axis] < bounds[c][axis] || origin[axis] > bounds[c][axis+2]) exit = -std::numeric_limits<double>::infinity();
          } else {
            const double a = (bounds[c][axis]-origin[axis])/direction[axis];
            const double b = (bounds[c][axis+2]-origin[axis])/direction[axis];
            entry = std::max(entry,std::min(a,b)); exit = std::min(exit,std::max(a,b));
          }
        }
        if (entry > exit) continue;
        for (std::size_t j = 0; j < other.rest.size(); ++j) {
          if (&skin == &other && (j == i || (j+1)%n == i)) continue;
          const auto edge = sub(other.rest[(j+1)%other.rest.size()],other.rest[j]);
          const double denominator = cross(normal,edge);
          if (std::abs(denominator) < 1e-12) continue;
          const auto delta = sub(other.rest[j],skin.rest[i]);
          const double ray = cross(delta,edge)/denominator, along = cross(delta,normal)/denominator;
          if (along < 0 || along > 1 || std::abs(ray) < 1e-7) continue;
          if (ray > 0) outward = std::min(outward,ray); else inward = std::min(inward,-ray);
        }
      }
      if (std::isfinite(inward)) widths.push_back(inward);
      skin.inward_limit[i] = inward; skin.outward_limit[i] = outward;
    }
    std::ranges::sort(widths);
    skin.width = widths.empty() ? 2*std::abs(skin.area)/skin.perimeter : widths[widths.size()/2];
    skin.radius = skin.width*(.18+.65*tension);
    std::vector<Point> gradient;
    skin_area(skin.rest,gradient);
    skin.gradient_norm.reserve(n);
    for (const auto g : gradient) skin.gradient_norm.push_back(dot(g,g));
    skin.elastic = std::make_shared<ElasticResponse>(n,1,std::pow(skin.radius*n/skin.perimeter,2));
    skin.neutral = skin.elastic->apply(skin.rest);
    skin.neutral_area = skin_area(skin.neutral,gradient);
  }
  prepare_skin_clearance(skins,overlaps);
  return reference;
}

inline void update_skin_targets(std::vector<Skin>& skins, bool localized) {
  for (auto& skin : skins) {
    const auto n = skin.rest.size();
    Point mean_drive{};
    for (std::size_t i = 0; i < n; ++i) {
      // Only an opposing wall limits the local drive. Free skin has no global
      // stretch ceiling; the elastic contact solve handles blocked patches.
      const double limit = skin.drive[i] < 0 ? .28*std::min(skin.inward_limit[i],skin.width) :
          .4*skin.outward_limit[i];
      const double drive = std::isfinite(limit) ? limit*std::tanh(skin.drive[i]/limit) : skin.drive[i];
      const auto displacement = mul(skin.normals[i],drive);
      skin.target[i] = add(skin.rest[i],displacement); mean_drive = add(mean_drive,displacement);
    }
    // A uniform pressure command has no translational degree of freedom.
    if (!localized) {
      mean_drive = mul(mean_drive,1.0/n);
      for (auto& p : skin.target) p = sub(p,mean_drive);
    }
  }
}

inline void prepare_skin_clearance(std::vector<Skin>& skins,
    const SkinOverlapMask& source_overlaps) {
  std::vector<std::array<double,4>> bounds;
  for (const auto& skin : skins) {
    const auto& points=skin.neutral;
    std::array<double,4> box{points[0].x,points[0].y,points[0].x,points[0].y};
    for (const auto p : points) {
      box[0]=std::min(box[0],p.x); box[1]=std::min(box[1],p.y);
      box[2]=std::max(box[2],p.x); box[3]=std::max(box[3],p.y);
    }
    bounds.push_back(box);
  }
  for (std::size_t c=0;c<skins.size();++c) {
    auto& skin=skins[c];
    const auto& neutral=skin.neutral;
    const auto n=neutral.size();
    skin.clearance_normals.resize(n); skin.clearance.resize(n); skin.clearance_active.resize(n);
    for (std::size_t i=0;i<n;++i) {
      const auto tangent=sub(neutral[(i+1)%n],neutral[(i+n-1)%n]);
      const double length=std::hypot(tangent.x,tangent.y);
      if (length<1e-12) continue;
      skin.clearance_active[i]=true;
      const Point normal{skin.polarity*tangent.y/length,-skin.polarity*tangent.x/length};
      skin.clearance_normals[i]=normal;
      // Both directions depend only on the reference skin, not on the current
      // force. Retain them across animated fields.
      for (std::size_t sign=0;sign<2;++sign) {
        const auto direction=mul(normal,sign ? -1:1);
        double reach=std::numeric_limits<double>::infinity();
        for (std::size_t offset=0;offset<skins.size();++offset) {
          const auto d=(c+offset)%skins.size();
          if (source_overlaps[c][d]) continue;
          const auto& box=bounds[d];
          const auto origin=neutral[i];
          const Point far{direction.x>0?box[2]:box[0],direction.y>0?box[3]:box[1]};
          const double toward_box=dot(direction,sub(far,origin));
          if (toward_box<=0) continue;
          const Point nearest{std::clamp(origin.x,box[0],box[2]),std::clamp(origin.y,box[1],box[3])};
          const auto separation=sub(nearest,origin);
          if (.9*dot(separation,separation)>=2*reach*toward_box) continue;
          for (std::size_t j=0;j<skins[d].neutral.size();++j) {
            if (c==d && i==j) continue;
            const auto delta=sub(skins[d].neutral[j],origin);
            const double toward=dot(direction,delta), distance=dot(delta,delta);
            // Free outward rays have unlimited reach. Concave patches and
            // opposing walls alone limit their own part of the skin.
            if (toward>0 && toward*toward>1e-20*distance) reach=std::min(reach,.9*distance/(2*toward));
          }
        }
        skin.clearance[i][sign]=reach;
      }
    }
  }
}

inline void limit_skin_clearance(std::vector<std::vector<Point>>& positions,
    const std::vector<Skin>& skins) {
  for (std::size_t c=0;c<skins.size();++c) {
    const auto& skin=skins[c];
    for (std::size_t i=0;i<skin.neutral.size();++i) {
      if (!skin.clearance_active[i]) continue;
      const auto normal=skin.clearance_normals[i];
      double amount=dot(sub(positions[c][i],skin.neutral[i]),normal);
      const double reach=std::abs(amount)>1e-12 ? skin.clearance[i][amount<0 ? 1:0] :
          std::numeric_limits<double>::infinity();
      if (std::isfinite(reach)) amount=reach>1e-12?reach*std::tanh(amount/reach):0;
      positions[c][i]=add(skin.neutral[i],mul(normal,amount));
    }
  }
}

inline bool solve(std::vector<InflateContourState>& states, const std::vector<Skin>& skins,
    const SkinReference& reference, const InflateIntent& intent, bool localized) {
  if (skins.empty()) return true;
  std::vector<std::vector<Point>> previous, candidate, free, gradients(skins.size()), responses(skins.size());
  std::vector<double> norm(skins.size()), goal(skins.size());
  std::vector<double> drive_min(skins.size(),std::numeric_limits<double>::infinity());
  std::vector<double> drive_max(skins.size(),-std::numeric_limits<double>::infinity());
  for (const auto& skin : skins) for (const double drive : skin.drive) {
    drive_min[skin.chamber] = std::min(drive_min[skin.chamber],drive);
    drive_max[skin.chamber] = std::max(drive_max[skin.chamber],drive);
  }
  for (const auto& skin : skins) {
    auto& state = states[skin.contour];
    state.positions = skin.rest;
    previous.push_back(state.positions);
    const auto n = skin.rest.size();
    free.push_back(skin.elastic->apply(skin.target));
    for (const auto value : skin.gradient_norm) norm[skin.chamber] += value;
    std::vector<Point> unused;
    const double neutral_area = skin.neutral_area;
    goal[skin.chamber] += skin.polarity*neutral_area*intent.area;
    // The common signed part of the drive adds/removes gas. Spatial variation
    // still redistributes pressure, with no discontinuous "uniform field" mode.
    // Measure the elastic targets, not an unrounded offset: the latter asks a
    // small counter to absorb the outer wall's lost corner area and reopens it.
    const double uniform = drive_min[skin.chamber] > 0 ? drive_min[skin.chamber] :
        drive_max[skin.chamber] < 0 ? drive_max[skin.chamber] : 0;
    if (uniform != 0) {
      auto uniform_target = skin.rest;
      for (std::size_t i = 0; i < n; ++i)
        uniform_target[i] = add(uniform_target[i],mul(sub(skin.target[i],skin.rest[i]),
            uniform/skin.drive[i]));
      const auto uniform_skin = skin.elastic->apply(uniform_target);
      goal[skin.chamber] += skin.polarity*(skin_area(uniform_skin,unused)-neutral_area);
    }
  }
  candidate = free;
  // A finite gas spring, not a volume projection. Local squeezing still pushes
  // the free skin, but deflation and rounding are allowed to lose enclosed area.
  for (int iteration = 0; iteration < 4; ++iteration) {
    std::vector<double> area(skins.size()), response(skins.size()), linear(skins.size());
    for (std::size_t c = 0; c < skins.size(); ++c) {
      const auto& skin = skins[c]; const auto group = skin.chamber;
      area[group] += skin.polarity*skin_area(candidate[c],gradients[c]);
      for (auto& g : gradients[c]) g = mul(g,skin.polarity);
      responses[c] = skin.elastic->apply(gradients[c]);
      for (std::size_t i = 0; i < skin.rest.size(); ++i) {
        response[group] += dot(gradients[c][i],responses[c][i]);
        linear[group] += dot(gradients[c][i],sub(free[c][i],candidate[c][i]));
      }
    }
    for (std::size_t c = 0; c < skins.size(); ++c) {
      const auto group = skins[c].chamber;
      const double compliance = norm[group]/(localized ? 2.0 : .35);
      const double pressure = (goal[group]-area[group]-linear[group])/std::max(1e-20,compliance+response[group]);
      for (std::size_t i = 0; i < candidate[c].size(); ++i)
        candidate[c][i] = add(free[c][i],mul(responses[c][i],pressure));
    }
  }
  const auto& source_overlaps=reference.overlaps;
  // Overlapping authored letters are valid filled geometry, not a collision
  // created by the solver. Preserve their independent skin/provenance.
  // previous is the immutable rest skin already checked by prepare_skins.
  if (!reference.valid) return false;
  limit_skin_clearance(candidate,skins);
  const auto goal_positions=candidate;
  std::vector<std::vector<double>> admitted;
  for (const auto& skin : skins) admitted.emplace_back(skin.rest.size(),1);
  auto accepted=previous;
  for (int iteration=0;iteration<32;++iteration) {
    auto pending=skin_contacts(previous,candidate,source_overlaps);
    if (pending.fraction==1 && simple_skins(candidate,source_overlaps)) {
      accepted=candidate; break;
    }
    if (pending.fraction>0) {
      auto trial=previous;
      for (std::size_t c=0;c<skins.size();++c) for (std::size_t i=0;i<trial[c].size();++i)
        trial[c][i]=add(previous[c][i],mul(sub(candidate[c][i],previous[c][i]),pending.fraction));
      if (simple_skins(trial,source_overlaps)) accepted=std::move(trial);
    }
    if (pending.constraints.empty()) break;
    auto limits=admitted;
    for (const auto& contact : pending.constraints) {
      double gap=0, response=0;
      for (const auto& w : contact.weights) {
        const auto motion=sub(candidate[w.skin][w.point],previous[w.skin][w.point]);
        const double closing=std::max(0.0,-dot(w.gradient,motion));
        gap+=dot(w.gradient,candidate[w.skin][w.point]);
        response+=closing*closing/std::max(1e-20,dot(motion,motion));
      }
      const double correction=std::max(0.0,contact.clearance-gap)/std::max(1e-20,response);
      for (const auto& w : contact.weights) {
        const auto motion=sub(candidate[w.skin][w.point],previous[w.skin][w.point]);
        const double closing=std::max(0.0,-dot(w.gradient,motion));
        const double fraction=std::max(0.0,1-correction*closing/std::max(1e-20,dot(motion,motion)));
        limits[w.skin][w.point]=std::min(limits[w.skin][w.point],admitted[w.skin][w.point]*fraction);
      }
    }
    admitted=std::move(limits);
    for (std::size_t c=0;c<skins.size();++c) for (std::size_t i=0;i<candidate[c].size();++i)
      candidate[c][i]=add(previous[c][i],mul(sub(goal_positions[c][i],previous[c][i]),admitted[c][i]));
  }
  candidate=std::move(accepted);
  for (std::size_t c = 0; c < skins.size(); ++c) {
    auto& state = states[skins[c].contour];
    state.positions = std::move(candidate[c]);
  }
  return true;
}
} // namespace vecto::core::inflate_detail
