# Deformation modes: one character exported with Deformation "Both" drawn three ways.
# The scene sets each node's deformation; code can change it at any time.
extends Node2D


func _ready() -> void:
	var names := {
		VectoCharacter.DEFORMATION_AUTOMATIC: "no mesh any mode changes",
		VectoCharacter.DEFORMATION_LIVE_MESH: "Live Mesh",
		VectoCharacter.DEFORMATION_CORRECTIONS: "Corrections",
		VectoCharacter.DEFORMATION_SKINNING: "Skinning only",
	}
	for arm in [$LiveMesh, $Corrections, $Skinning]:
		arm.play("sweep")
		print(arm.name, " draws with ", names[arm.get_deformation_in_effect()])
