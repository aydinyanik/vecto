// GAME-034: VectoBoneFollower, a Node2D placed under a VectoCharacter that follows one of its
// Bones, nodes or attach points every frame, so a weapon or a particle emitter rides the hand
// (runtime/spec/format.md section 23.3).
//
// Each process frame it reads the target's frame from the character's drawn pose (the same
// frame get_bone_transform gives, so between level-of-detail update frames it holds still with
// the drawing) and sets its own global position, and its rotation and scale when asked.
#pragma once

#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/variant/string.hpp>

namespace vecto_godot {

class VectoCharacter;

class VectoBoneFollower : public godot::Node2D {
    GDCLASS(VectoBoneFollower, godot::Node2D)

public:
    // The Bone, node or attach point to follow, by name.
    void set_target(const godot::String& target);
    godot::String get_target() const;
    // Take the target's rotation (on by default) and its scale (off by default); otherwise the
    // follower keeps its own.
    void set_follow_rotation(bool follow);
    bool get_follow_rotation() const;
    void set_follow_scale(bool follow);
    bool get_follow_scale() const;
    // The VectoCharacter it follows: its nearest VectoCharacter ancestor, or null.
    VectoCharacter* get_character() const;
    // Moves the follower onto the target now (process frames do it on their own).
    void update_follow();

protected:
    static void _bind_methods();
    void _notification(int p_what);

private:
    godot::String target_;
    bool follow_rotation_ = true;
    bool follow_scale_ = false;
    bool warned_ = false;  // one warning per unknown target name
};

}  // namespace vecto_godot
