// GAME-070: compares the C API sample's OBJ with `vchar pose <file> <action> <frame>
// --vertices --indices` for the same file, action and frame: the same draws (slot, page,
// blend mode) in the same order, the same vertex positions and UVs bit for bit, the same
// triangles, and one usemtl per run of draws sharing page and blend mode.
//
//   vecto_runtime_c_api_obj_compare <sample.obj> <vchar output>

#include "../../tests/check.hpp"
#include "../../tools/include/vecto_runtime_tools/number_text.hpp"

#include <charconv>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Draw {
  std::string slot;
  std::string material;  // page<p>_<blend>
  std::vector<float> vertices;  // x y u v per vertex (vchar)
  std::vector<std::uint32_t> indices;  // absolute (OBJ) or relative to the draw (vchar)
};

bool parse_float(const std::string& text, float& out) {
  const auto result = vecto_runtime::tools::parse_decimal(text.data(), text.data() + text.size(), out);
  return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

std::vector<std::string> words(const std::string& line) {
  std::istringstream stream(line);
  std::vector<std::string> out;
  std::string word;
  while (stream >> word) {
    out.push_back(word);
  }
  return out;
}

bool same_bits(float a, float b) {
  return std::memcmp(&a, &b, sizeof(float)) == 0;
}

// vchar: "draw <slot> page <p> <blend>", then vertex lines, then "  indices ...".
bool read_vchar(const std::string& text, std::vector<Draw>& draws) {
  std::istringstream stream(text);
  std::string line;
  bool in_draws = false;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.rfind("# draws", 0) == 0) {
      in_draws = true;
      continue;
    }
    if (!in_draws) {
      continue;
    }
    if (line.rfind("draw ", 0) == 0) {
      const std::size_t page = line.rfind(" page ");
      if (page == std::string::npos) {
        return false;
      }
      const std::vector<std::string> tail = words(line.substr(page + 6));
      if (tail.size() != 2) {
        return false;
      }
      draws.push_back(Draw{line.substr(5, page - 5), "page" + tail[0] + "_" + tail[1], {}, {}});
      continue;
    }
    const std::vector<std::string> fields = words(line);
    if (draws.empty() || fields.empty()) {
      return false;
    }
    if (fields[0] == "indices") {
      for (std::size_t index = 1; index < fields.size(); ++index) {
        draws.back().indices.push_back(static_cast<std::uint32_t>(std::stoul(fields[index])));
      }
      continue;
    }
    if (fields.size() != 8) {
      return false;
    }
    for (std::size_t index = 0; index < 4; ++index) {
      float value = 0;
      if (!parse_float(fields[index], value)) {
        return false;
      }
      draws.back().vertices.push_back(value);
    }
  }
  return in_draws;
}

// OBJ: v, vt, usemtl, g, f lines.
bool read_obj(const std::string& text, std::vector<float>& positions, std::vector<float>& uvs,
              std::vector<Draw>& draws, std::size_t& materials) {
  std::istringstream stream(text);
  std::string line;
  std::string material;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::vector<std::string> fields = words(line);
    if (fields.empty() || fields[0] == "#") {
      continue;
    }
    if (fields[0] == "v" || fields[0] == "vt") {
      std::vector<float>& target = fields[0] == "v" ? positions : uvs;
      float a = 0;
      float b = 0;
      if (fields.size() < 3 || !parse_float(fields[1], a) || !parse_float(fields[2], b)) {
        return false;
      }
      target.push_back(a);
      target.push_back(b);
    } else if (fields[0] == "usemtl" && fields.size() == 2) {
      material = fields[1];
      ++materials;
    } else if (fields[0] == "g") {
      draws.push_back(Draw{line.substr(2), material, {}, {}});
    } else if (fields[0] == "f" && fields.size() == 4 && !draws.empty()) {
      for (std::size_t corner = 1; corner < 4; ++corner) {
        const std::string& token = fields[corner];
        const std::size_t slash = token.find('/');
        if (slash == std::string::npos || token.substr(0, slash) != token.substr(slash + 1)) {
          return false;
        }
        draws.back().indices.push_back(static_cast<std::uint32_t>(std::stoul(token.substr(0, slash)) - 1));
      }
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: vecto_runtime_c_api_obj_compare <sample.obj> <vchar output>\n");
    return 2;
  }
  std::vector<Draw> expected;
  VR_CHECK(read_vchar(vecto_runtime::test::read_text(argv[2]), expected));
  std::vector<float> positions;
  std::vector<float> uvs;
  std::vector<Draw> written;
  std::size_t materials = 0;
  VR_CHECK(read_obj(vecto_runtime::test::read_text(argv[1]), positions, uvs, written, materials));
  VR_CHECK(!expected.empty());
  VR_CHECK(written.size() == expected.size());
  VR_CHECK(positions.size() == uvs.size());

  std::size_t runs = 0;
  std::uint32_t first = 0;  // the draw's first vertex in the OBJ
  for (std::size_t draw = 0; draw < expected.size() && draw < written.size(); ++draw) {
    const Draw& want = expected[draw];
    const Draw& got = written[draw];
    VR_CHECK(got.slot == want.slot);
    VR_CHECK(got.material == want.material);
    runs += draw == 0 || want.material != expected[draw - 1].material ? 1 : 0;
    const std::uint32_t count = static_cast<std::uint32_t>(want.vertices.size() / 4);
    VR_CHECK(2u * (first + count) <= positions.size());
    for (std::uint32_t vertex = 0; vertex < count && 2u * (first + count) <= positions.size(); ++vertex) {
      const std::size_t at = 2u * (first + vertex);
      VR_CHECK(same_bits(positions[at], want.vertices[4u * vertex]));
      VR_CHECK(same_bits(positions[at + 1], want.vertices[4u * vertex + 1]));
      VR_CHECK(same_bits(uvs[at], want.vertices[4u * vertex + 2]));
      VR_CHECK(same_bits(uvs[at + 1], want.vertices[4u * vertex + 3]));
    }
    VR_CHECK(got.indices.size() == want.indices.size());
    for (std::size_t index = 0; index < got.indices.size() && index < want.indices.size(); ++index) {
      VR_CHECK(got.indices[index] - first == want.indices[index]);
    }
    first += count;
  }
  VR_CHECK(2u * first == positions.size());
  VR_CHECK(materials == runs);
  std::printf("%zu draws, %u vertices, %zu draw ranges\n", written.size(), first, materials);
  return vecto_runtime::test::finish("vecto_runtime_c_api_obj_compare");
}
