#include "fixture_pose.hpp"
#include <cgltf.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace vecto::gltf_probe {
namespace {
void check(bool value) { if (!value) throw std::runtime_error("Unsupported or invalid bounded glTF fixture"); }
FixtureMatrix multiply(const FixtureMatrix& a, const FixtureMatrix& b) {
    FixtureMatrix r{};
    for (size_t c=0;c<4;++c) for (size_t row=0;row<4;++row)
        for (size_t k=0;k<4;++k) r[c*4+row] += a[k*4+row]*b[c*4+k];
    return r;
}
}
FixturePose::FixturePose(const char* path) {
    cgltf_options options{}; cgltf_data* raw{};
    check(cgltf_parse_file(&options, path, &raw) == cgltf_result_success);
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    check(cgltf_load_buffers(&options, raw, path) == cgltf_result_success);
    check(cgltf_validate(raw) == cgltf_result_success);
    check(raw->extensions_required_count == 0 && raw->meshes_count == 1 && raw->skins_count == 1 && raw->animations_count == 1);
    const auto& mesh=raw->meshes[0]; check(mesh.primitives_count == 1);
    const auto& primitive=mesh.primitives[0];
    check(primitive.type == cgltf_primitive_type_triangles && primitive.targets_count == 0 && primitive.indices);
    const cgltf_accessor *position{}, *normal{}, *joints{}, *weights{};
    for (size_t i=0;i<primitive.attributes_count;++i) {
        const auto& attr=primitive.attributes[i];
        if (attr.type == cgltf_attribute_type_position) position=attr.data;
        if (attr.type == cgltf_attribute_type_normal) normal=attr.data;
        if (attr.type == cgltf_attribute_type_joints && attr.index == 0) joints=attr.data;
        if (attr.type == cgltf_attribute_type_weights && attr.index == 0) weights=attr.data;
    }
    check(position && normal && joints && weights && position->count < 65536);
    check(normal->count == position->count && joints->count == position->count && weights->count == position->count);
    vertices_.resize(position->count);
    for (size_t i=0;i<vertices_.size();++i) {
        auto& v=vertices_[i]; cgltf_uint j[4]{};
        check(cgltf_accessor_read_float(position,i,v.position.data(),3));
        check(cgltf_accessor_read_float(normal,i,v.normal.data(),3));
        check(cgltf_accessor_read_float(weights,i,v.weights.data(),4));
        check(cgltf_accessor_read_uint(joints,i,j,4));
        for (size_t k=0;k<4;++k) { check(j[k] < raw->skins[0].joints_count); v.joints[k]=uint16_t(j[k]); }
    }
    for (size_t i=0;i<primitive.indices->count;++i) {
        auto index=cgltf_accessor_read_index(primitive.indices,i); check(index < vertices_.size());
        indices_.push_back(uint16_t(index));
    }
    const auto& skin=raw->skins[0]; check(skin.joints_count == 6 && skin.inverse_bind_matrices);
    for (size_t i=0;i<skin.joints_count;++i) {
        const auto* node=skin.joints[i];
        check(!node->parent && !node->has_matrix && !node->has_rotation && !node->has_scale);
        pivots_.push_back({node->translation[0],node->translation[1],node->translation[2]});
        FixtureMatrix inverse{};
        check(cgltf_accessor_read_float(skin.inverse_bind_matrices,i,inverse.data(),16));
        inverse_bind_.push_back(inverse);
    }
    const auto& animation=raw->animations[0]; check(animation.channels_count == 2);
    const auto& channel=animation.channels[0]; const auto& sampler=*channel.sampler;
    check(channel.target_path == cgltf_animation_path_type_rotation && sampler.interpolation == cgltf_interpolation_type_linear);
    const auto joint=std::find(skin.joints, skin.joints+skin.joints_count, channel.target_node);
    check(joint != skin.joints+skin.joints_count); animated_joint_=size_t(joint-skin.joints);
    check(sampler.input->count >= 2 && sampler.input->count == sampler.output->count);
    for (size_t i=0;i<sampler.input->count;++i) {
        float time{}; std::array<float,4> rotation{};
        check(cgltf_accessor_read_float(sampler.input,i,&time,1));
        check(cgltf_accessor_read_float(sampler.output,i,rotation.data(),4));
        check(std::isfinite(time) && (times_.empty() || time > times_.back()));
        times_.push_back(time); rotations_.push_back(rotation);
    }
    const auto& camera_channel=animation.channels[1];
    const auto* node=camera_channel.target_node;
    check(raw->cameras_count==1 && node && node->camera==&raw->cameras[0]);
    check(!node->parent && !node->has_matrix && !node->has_scale);
    check(camera_channel.target_path==cgltf_animation_path_type_translation);
    const auto& camera_sampler=*camera_channel.sampler;
    check(camera_sampler.interpolation==cgltf_interpolation_type_linear && camera_sampler.input==sampler.input);
    check(camera_sampler.output->count==times_.size());
    check(node->camera->type==cgltf_camera_type_perspective);
    const auto& projection=node->camera->data.perspective;
    check(projection.has_aspect_ratio && projection.has_zfar && projection.aspect_ratio>0
        && projection.znear>0 && projection.zfar>projection.znear && projection.yfov>0 && projection.yfov<3.141593f);
    camera_.vertical_fov=projection.yfov; camera_.aspect=projection.aspect_ratio;
    camera_.near_plane=projection.znear; camera_.far_plane=projection.zfar;
    cgltf_node_transform_world(node,camera_.world.data());
    for (size_t i=0;i<times_.size();++i) {
        std::array<float,3> position{};
        check(cgltf_accessor_read_float(camera_sampler.output,i,position.data(),3));
        for (float value:position) check(std::isfinite(value));
        camera_positions_.push_back(position);
    }
    verify_samples();
}
FixtureCamera FixturePose::evaluate_camera(double source_seconds) const {
    check(std::isfinite(source_seconds));
    const float time=float(std::clamp(source_seconds,double(times_.front()),double(times_.back())));
    const auto high=std::upper_bound(times_.begin(),times_.end(),time);
    const size_t b=std::min(size_t(high-times_.begin()),times_.size()-1), a=b ? b-1 : 0;
    const float t=a==b ? 0 : (time-times_[a])/(times_[b]-times_[a]);
    auto result=camera_;
    for (size_t i=0;i<3;++i) result.world[12+i]=(1-t)*camera_positions_[a][i]+t*camera_positions_[b][i];
    return result;
}
void FixturePose::verify_samples() const {
    const auto near=[](double a,double b) { check(std::abs(a-b)<1e-5); };
    for (const auto& sample:std::array<std::array<double,2>,3>{{{0,3},{1,3.2},{2,4}}}) {
        const auto camera=evaluate_camera(sample[0]);
        near(camera.world[12],sample[1]); near(camera.world[13],2.8); near(camera.world[14],5);
        near(camera.vertical_fov,3.141592653589793/4); near(camera.aspect,1);
        near(camera.near_plane,.1); near(camera.far_plane,100);
        const auto skin=evaluate(sample[0]);
        for (const auto& matrix:skin) for (size_t i=0;i<16;++i) near(matrix[i],i%5==0 ? 1 : 0);
    }
    near(evaluate(.5)[3][0],std::cos(.8)); near(evaluate(.5)[3][1],-std::sin(.8));
    near(evaluate_camera(.25).world[12],2.9);
    // Camera optical axis at the first key points at (0,1,0), with no handedness flip.
    const double distance=std::sqrt(3*3+1.8*1.8+5*5);
    for (size_t i=0;i<3;++i) near(camera_.world[8+i],std::array<double,3>{3,1.8,5}[i]/distance);
    for (double t:{-4.,0.,2.,8.}) {
        const double endpoint=t<=0 ? 0 : 2;
        check(evaluate(t)==evaluate(endpoint)); check(evaluate_camera(t)==evaluate_camera(endpoint));
    }
    const auto skin=evaluate(.37); const auto camera=evaluate_camera(.37);
    for (double t:{2.,0.,1.75,.125,1.}) { (void)evaluate(t); (void)evaluate_camera(t); }
    check(skin==evaluate(.37) && camera==evaluate_camera(.37));
}
std::vector<FixtureMatrix> FixturePose::evaluate(double source_seconds) const {
    check(std::isfinite(source_seconds));
    const float time=float(std::clamp(source_seconds,double(times_.front()),double(times_.back())));
    auto high=std::upper_bound(times_.begin(),times_.end(),time);
    size_t b=std::min(size_t(high-times_.begin()),times_.size()-1), a=b ? b-1 : 0;
    const float t=a==b ? 0 : (time-times_[a])/(times_[b]-times_[a]);
    auto qa=rotations_[a], qb=rotations_[b]; float dot=0;
    for (size_t i=0;i<4;++i) dot+=qa[i]*qb[i];
    if (dot < 0) { dot=-dot; for (auto& value:qb) value=-value; }
    float wa=1-t, wb=t;
    if (dot < .9995f) {
        const float angle=std::acos(std::clamp(dot,-1.f,1.f));
        wa=std::sin((1-t)*angle)/std::sin(angle); wb=std::sin(t*angle)/std::sin(angle);
    }
    std::array<float,4> q{}; float length=0;
    for (size_t i=0;i<4;++i) { q[i]=wa*qa[i]+wb*qb[i]; length+=q[i]*q[i]; }
    check(length>0); for (auto& value:q) value/=std::sqrt(length);
    std::vector<FixtureMatrix> result;
    for (size_t joint=0;joint<pivots_.size();++joint) {
        float x=0,y=0,z=0,w=1;
        if (joint==animated_joint_) { x=q[0];y=q[1];z=q[2];w=q[3]; }
        FixtureMatrix local{1-2*y*y-2*z*z,2*x*y+2*z*w,2*x*z-2*y*w,0,
            2*x*y-2*z*w,1-2*x*x-2*z*z,2*y*z+2*x*w,0,
            2*x*z+2*y*w,2*y*z-2*x*w,1-2*x*x-2*y*y,0,
            pivots_[joint][0],pivots_[joint][1],pivots_[joint][2],1};
        result.push_back(multiply(local,inverse_bind_[joint]));
    }
    return result;
}
}
