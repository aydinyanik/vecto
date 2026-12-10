# Level of detail: characters far from a focus point pose less often and with cheaper
# deformation. One character stands off screen and does not pose at all.
extends Node2D

const FOCUS := Vector2(200, 270)


func _ready() -> void:
	for arm in get_tree().get_nodes_in_group("crowd"):
		arm.play("sweep", 0, 0.0)
		arm.set_track_loop(0, true)
	$OffScreen.play("sweep")


func _process(_delta: float) -> void:
	for arm in get_tree().get_nodes_in_group("crowd"):
		var distance: float = arm.position.distance_to(FOCUS)
		if distance < 200.0:
			set_detail(arm, VectoCharacter.DEFORMATION_LIVE_MESH, 1)  # every frame
		elif distance < 500.0:
			set_detail(arm, VectoCharacter.DEFORMATION_CORRECTIONS, 2)  # every second frame
		else:
			set_detail(arm, VectoCharacter.DEFORMATION_SKINNING, 4)  # every fourth frame


# Assign only what changes: setting a level of detail starts a new pose.
func set_detail(arm: VectoCharacter, deformation: int, interval: int) -> void:
	if arm.deformation != deformation:
		arm.deformation = deformation
	if arm.update_interval != interval:
		arm.update_interval = interval


func _exit_tree() -> void:
	for arm in get_children():
		print(arm.name, " posed ", arm.get_debug_pose_count(), " times")
