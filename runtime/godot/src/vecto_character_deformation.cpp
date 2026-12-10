// GAME-013: which deformation data set a character exported with Deformation Both draws:
// Live Mesh (Vecto's Mesh solver, the default) or the fitted corrections (cheaper, with the
// drift the file states). The node keeps the choice across character reloads and gives it to
// its runtime instance (vecto_runtime::Instance::set_deformation).

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>

namespace vecto_godot {

void VectoCharacter::bind_deformation_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;
    ClassDB::bind_method(D_METHOD("set_deformation", "mode"), &VectoCharacter::set_deformation);
    ClassDB::bind_method(D_METHOD("get_deformation"), &VectoCharacter::get_deformation);
    // GAME-052: Skinning Only, the constants and the mode in effect.
    ClassDB::bind_method(D_METHOD("get_deformation_in_effect"), &VectoCharacter::get_deformation_in_effect);
    BIND_ENUM_CONSTANT(DEFORMATION_AUTOMATIC);
    BIND_ENUM_CONSTANT(DEFORMATION_LIVE_MESH);
    BIND_ENUM_CONSTANT(DEFORMATION_CORRECTIONS);
    BIND_ENUM_CONSTANT(DEFORMATION_SKINNING);
    ADD_PROPERTY(PropertyInfo(godot::Variant::INT, "deformation", godot::PROPERTY_HINT_ENUM,
                              "Automatic,Live Mesh,Corrections,Skinning Only"),
                 "set_deformation", "get_deformation");
}

// GAME-052: the data set the meshes use now (DEFORMATION_AUTOMATIC: nothing to deform).
int VectoCharacter::get_deformation_in_effect() {
    if (!ensure_instance()) {
        return DEFORMATION_AUTOMATIC;
    }
    return static_cast<int>(instance_->deformation_in_effect());
}

void VectoCharacter::set_deformation(int mode) {
    const int clamped = std::clamp(mode, 0, 3);  // GAME-052: 3 is Skinning Only
    if (clamped == deformation_) {
        return;  // GAME-061: the mode it already has changes nothing
    }
    deformation_ = clamped;
    if (instance_) {
        instance_->set_deformation(static_cast<vecto_runtime::Deformation>(deformation_));
        pose_current_ = false;
        uploaded_output_ = 0;  // GAME-061: the mode changes what is drawn
        upload();
    }
}

int VectoCharacter::get_deformation() const {
    return deformation_;
}

}  // namespace vecto_godot
