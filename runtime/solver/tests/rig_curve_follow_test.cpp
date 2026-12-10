// Curve Follow against Vecto's numbers (GAME-014). Reads section A of the dump that
// tests/rig_curve_follow_dump.cpp wrote from Vecto's unchanged Rig Binding code
// (runtime/solver/tests/data/rig_curve_follow_reference.txt): each route's Bones and joint
// settings, the posed joints, the plan's spines and widths, and grid points with their mapped
// positions. Builds and maps the same routes with the solver library and requires every
// number bit for bit: the multiply-adds Vecto's build contracted are written out with std::fma,
// so the result does not depend on the compiler.
//
//   vecto-runtime-solver-curve-follow-tests <reference file>

#include "vecto/core/rig_curve_follow.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace vecto::core;

int failures = 0;
std::size_t compared = 0;

struct Line final {
  std::string key;
  std::vector<double> numbers;
  std::vector<std::uint64_t> integers;
};

bool parse(const std::string& text, Line& out) {
  std::istringstream stream(text);
  if (!(stream >> out.key)) return false;
  std::string token;
  while (stream >> token) {
    if (token.size() == 17 && token[0] == 'd')
      out.numbers.push_back(std::bit_cast<double>(static_cast<std::uint64_t>(std::stoull(token.substr(1), nullptr, 16))));
    else if (token.size() > 1 && token[0] == 'i')
      out.integers.push_back(std::stoull(token.substr(1)));
  }
  return true;
}

bool ends_with(const std::string& text, const std::string& suffix) {
  return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

void same(double actual, double expected, const std::string& where) {
  ++compared;
  if (std::bit_cast<std::uint64_t>(actual) == std::bit_cast<std::uint64_t>(expected)) return;
  if (++failures <= 10) std::fprintf(stderr, "%s: %.17g, Vecto %.17g\n", where.c_str(), actual, expected);
}

void same_spine(const RigSpine& spine, const std::vector<double>& numbers, const std::string& where) {
  std::vector<double> mine;
  for (const auto& joint : spine.joints) {
    mine.push_back(joint.x);
    mine.push_back(joint.y);
  }
  mine.insert(mine.end(), spine.before.begin(), spine.before.end());
  mine.insert(mine.end(), spine.after.begin(), spine.after.end());
  mine.insert(mine.end(), spine.start.begin(), spine.start.end());
  if (mine.size() != numbers.size()) {
    ++failures;
    std::fprintf(stderr, "%s: %zu numbers, Vecto %zu\n", where.c_str(), mine.size(), numbers.size());
    return;
  }
  for (std::size_t i = 0; i < mine.size(); ++i) same(mine[i], numbers[i], where);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto-runtime-solver-curve-follow-tests <reference file>\n");
    return 2;
  }
  std::ifstream file(argv[1], std::ios::binary);
  if (!file) {
    std::fprintf(stderr, "cannot read %s\n", argv[1]);
    return 2;
  }
  std::vector<RigCurveBone> bones;
  std::vector<RigCurveJoint> joints;
  double widths[3] = {1, 1, 1};
  RigCurveFollow follow;
  std::size_t routes = 0, poses = 0, points = 0;
  std::string text;
  while (std::getline(file, text)) {
    Line line;
    if (!parse(text, line) || line.key.rfind("cf.", 0) != 0) continue;  // section A only
    const auto& n = line.numbers;
    if (ends_with(line.key, ".bones")) {
      bones.clear();
      joints.clear();
      ++routes;
    } else if (line.key.find(".bone.") != std::string::npos && n.size() == 8) {
      bones.push_back({{n[0], n[1]}, n[2], n[3]});
      joints.push_back({n[4], n[5], n[6], n[7]});
    } else if (ends_with(line.key, ".widths") && n.size() == 3) {
      widths[0] = n[0];
      widths[1] = n[1];
      widths[2] = n[2];
    } else if (ends_with(line.key, ".joints")) {
      std::vector<Point> posed;
      for (std::size_t i = 0; i + 1 < n.size(); i += 2) posed.push_back({n[i], n[i + 1]});
      if (build_rig_curve_follow(bones, posed, joints, widths[0], widths[1], widths[2], follow) != RigCurveProblem::none) {
        ++failures;
        std::fprintf(stderr, "%s: the route does not build\n", line.key.c_str());
      }
      ++poses;
    } else if (ends_with(line.key, ".rest")) {
      same_spine(follow.rest, n, line.key);
    } else if (ends_with(line.key, ".posed")) {
      same_spine(follow.posed, n, line.key);
    } else if (ends_with(line.key, ".width") && !n.empty()) {
      if (follow.width.size() + 1 != n.size()) {
        ++failures;
        std::fprintf(stderr, "%s: %zu widths, Vecto %zu\n", line.key.c_str(), follow.width.size(), n.size() - 1);
        continue;
      }
      for (std::size_t i = 0; i < follow.width.size(); ++i) same(follow.width[i], n[i], line.key);
      same(follow.total, n.back(), line.key);
    } else if (ends_with(line.key, ".map") && n.size() == 4) {
      const Point mapped = map_rig_curve_follow({n[0], n[1]}, follow);
      same(mapped.x, n[2], line.key);
      same(mapped.y, n[3], line.key);
      ++points;
    }
  }
  if (routes == 0 || points == 0) {
    std::fprintf(stderr, "no Curve Follow numbers in %s\n", argv[1]);
    return 1;
  }
  std::printf("curve follow: %zu routes, %zu poses, %zu points, %zu numbers compared, %d differ\n", routes, poses,
              points, compared, failures);
  return failures == 0 ? 0 : 1;
}
