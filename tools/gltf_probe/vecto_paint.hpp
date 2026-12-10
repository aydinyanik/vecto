#pragma once
#include <cstdint>
#include <memory>
class SkCanvas;
class GrRecordingContext;
namespace vecto::gltf_probe {
class VectoPaint final {
public:
    explicit VectoPaint(bool scene);
    ~VectoPaint();
    void draw(SkCanvas& canvas, GrRecordingContext* context, uint32_t width);
    void verify_cache() const;
    void edit();
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
